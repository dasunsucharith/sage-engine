#include "sage/ui/game_ui.h"

#include "sage/core/localization.h"
#include "sage/platform/window.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/Elements/ElementFormControl.h>
#include <RmlUi_Platform_SDL.h>
#include <RmlUi_Renderer_GL3.h>
#include <SDL3/SDL.h>

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <stb_image.h> // Implementation lives in gl_renderer.cpp
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>

namespace sage {

namespace fs = std::filesystem;

namespace {

// RmlUi's GL3 backend only decodes TGA files; this one loads PNG/JPG through stb_image.
class SageRmlRenderer final : public RenderInterface_GL3 {
public:
    Rml::TextureHandle LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) override {
        int w = 0, h = 0, n = 0;
        unsigned char* px = stbi_load(source.c_str(), &w, &h, &n, 4);
        if (!px) {
            Rml::Log::Message(Rml::Log::LT_WARNING, "Could not load image '%s' (PNG/JPG/TGA supported)", source.c_str());
            return {};
        }
        // RmlUi works with premultiplied alpha.
        const std::size_t count = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
        for (std::size_t i = 0; i < count; ++i) {
            unsigned char* p = px + i * 4;
            const unsigned a = p[3];
            p[0] = static_cast<unsigned char>(p[0] * a / 255u);
            p[1] = static_cast<unsigned char>(p[1] * a / 255u);
            p[2] = static_cast<unsigned char>(p[2] * a / 255u);
        }
        dimensions = {w, h};
        const Rml::TextureHandle handle =
            GenerateTexture({reinterpret_cast<const Rml::byte*>(px), count * 4u}, dimensions);
        stbi_image_free(px);
        return handle;
    }
};

// Sends RmlUi's messages to the SAGE log, so .rml/.rcss mistakes show up with file names.
class SageRmlSystem final : public SystemInterface_SDL {
public:
    explicit SageRmlSystem(SDL_Window* window) : SystemInterface_SDL(window) {}
    const Localization* localization = nullptr;
    // RmlUi passes every text it loads through here: @{key} becomes the translated string.
    int TranslateString(Rml::String& translated, const Rml::String& input) override {
        if (!localization || input.find("@{") == Rml::String::npos) {
            translated = input;
            return 0;
        }
        translated = localization->translateText(input);
        return 1;
    }
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        if (type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT) {
            std::cerr << "[SAGE][UI] Error: " << message << "\n";
        } else if (type == Rml::Log::LT_WARNING) {
            std::cerr << "[SAGE][UI] Warning: " << message << "\n";
        }
        return true;
    }
};

} // namespace

struct GameUI::Impl : public Rml::EventListener {
    SDL_Window* window = nullptr;
    fs::path root;
    std::unique_ptr<SageRmlSystem> system;
    std::unique_ptr<SageRmlRenderer> renderer;
    Rml::Context* context = nullptr;
    bool ready = false;
    int width = 1280, height = 720;
    float uiScale = 1.0f;
    int stickZoneX = 0, stickZoneY = 0; // Gamepad stick navigation state
    const Localization* localization = nullptr;
    std::uint64_t reloads = 0;          // Lets scripts notice that Lua-set text was lost

    struct Doc {
        Rml::ElementDocument* element = nullptr;
        std::string path;           // As given (relative to the project root)
        fs::path file;              // Absolute
        fs::file_time_type stamp{}; // Newest of the .rml and the .rcss files next to it
        bool visible = false;
        bool modal = false;
    };
    std::map<int, Doc> docs;
    int nextId = 1;
    std::vector<GameUIEvent> events;

    fs::path resolve(const std::string& path) const {
        const fs::path p(path);
        return p.is_absolute() ? p : (root / p);
    }

    static fs::file_time_type newestStamp(const fs::path& rml) {
        std::error_code ec;
        fs::file_time_type newest = fs::last_write_time(rml, ec);
        for (const auto& entry : fs::directory_iterator(rml.parent_path(), ec)) {
            if (entry.path().extension() == ".rcss") newest = std::max(newest, fs::last_write_time(entry.path(), ec));
        }
        return newest;
    }

    int idOf(const Rml::ElementDocument* d) const {
        for (const auto& [id, doc] : docs)
            if (doc.element == d) return id;
        return 0;
    }

    Rml::Element* element(int document, const std::string& id) const {
        const auto it = docs.find(document);
        if (it == docs.end() || !it->second.element) return nullptr;
        return it->second.element->GetElementById(id);
    }

    void applyScale() {
        if (!context) return;
        const float resolution = std::clamp(static_cast<float>(height) / 1080.0f, 0.5f, 3.0f);
        context->SetDensityIndependentPixelRatio(resolution * uiScale);
    }

    // Keyboard/gamepad navigation needs a focused element: the `autofocus` one if the
    // topmost visible document has it, else its first button.
    // A modal document (settings, new world...) takes focus from the page under it.
    void ensureFocus() {
        Rml::ElementDocument* top = nullptr;
        for (const auto& [id, doc] : docs) {
            if (doc.visible && doc.element && (!top || doc.modal)) top = doc.element;
        }
        if (!top) return;
        Rml::Element* f = context->GetFocusElement();
        if (f && f->GetTagName() != "body" && f->IsVisible() && f->GetOwnerDocument() == top) return;
        Rml::ElementList found;
        top->QuerySelectorAll(found, "[autofocus]");
        if (found.empty()) top->GetElementsByTagName(found, "button");
        for (Rml::Element* e : found) {
            if (e->IsVisible() && e->Focus(false)) return; // Invisible until the player navigates
        }
    }

    void listen(Rml::ElementDocument* d) {
        d->AddEventListener(Rml::EventId::Click, this);
        d->AddEventListener(Rml::EventId::Change, this);
        d->AddEventListener(Rml::EventId::Submit, this);
    }

    // Queues clicks/changes for Lua (gameui.events()).
    void ProcessEvent(Rml::Event& event) override {
        Rml::Element* target = event.GetTargetElement();
        // Walk up to the nearest element that names an action (clicks on a button's label
        // text should still report the button).
        Rml::Element* named = target;
        while (named && !named->HasAttribute("data-action") && named->GetId().empty()) named = named->GetParentNode();
        if (!named) return;
        GameUIEvent e;
        e.document = idOf(named->GetOwnerDocument());
        e.action = named->HasAttribute("data-action") ? named->GetAttribute<Rml::String>("data-action", "") : named->GetId();
        const Rml::EventId id = event.GetId();
        e.type = id == Rml::EventId::Click ? "click" : (id == Rml::EventId::Change ? "change" : "submit");
        if (auto* control = dynamic_cast<Rml::ElementFormControl*>(named)) {
            if (control->GetAttribute<Rml::String>("type", "") == "checkbox") {
                e.value = control->HasAttribute("checked") ? "true" : "false";
            } else {
                e.value = control->GetValue();
            }
        } else if (named->HasAttribute("data-value")) {
            e.value = named->GetAttribute<Rml::String>("data-value", "");
        }
        if (e.type == "click" && dynamic_cast<Rml::ElementFormControl*>(named) &&
            named->GetAttribute<Rml::String>("type", "") != "button" && named->GetTagName() != "button") {
            return; // Clicks on sliders/checkboxes arrive as "change"; don't report them twice
        }
        events.push_back(std::move(e));
    }
};

GameUI::GameUI() : m_impl(std::make_unique<Impl>()) {}
GameUI::~GameUI() { shutdown(); }

bool GameUI::isReady() const { return m_impl->ready; }

bool GameUI::initialize(Window& window, const fs::path& projectRoot) {
    Impl& m = *m_impl;
    m.window = window.nativeWindow();
    m.root = projectRoot;
    m.width = window.width();
    m.height = window.height();

    Rml::String message;
    if (!RmlGL3::Initialize(&message)) {
        std::cerr << "[SAGE][UI] OpenGL functions for the game UI unavailable: " << message << " (game UI disabled)\n";
        return false;
    }
    m.renderer = std::make_unique<SageRmlRenderer>();
    if (!*m.renderer) {
        std::cerr << "[SAGE][UI] Could not create the game UI renderer (game UI disabled)\n";
        m.renderer.reset();
        RmlGL3::Shutdown();
        return false;
    }
    m.system = std::make_unique<SageRmlSystem>(m.window);
    m.system->localization = m.localization;
    Rml::SetSystemInterface(m.system.get());
    Rml::SetRenderInterface(m.renderer.get());
    Rml::Initialise();

    int fonts = 0;
    std::error_code ec;
    const fs::path fontDir = projectRoot / "assets" / "fonts";
    for (const auto& entry : fs::directory_iterator(fontDir, ec)) {
        const auto ext = entry.path().extension().string();
        if (ext != ".ttf" && ext != ".otf") continue;
        const bool fallback = entry.path().filename().string().find("Regular") != std::string::npos && fonts == 0;
        if (Rml::LoadFontFace(entry.path().string(), fallback)) ++fonts;
    }
    if (fonts == 0) {
        std::cerr << "[SAGE][UI] No fonts found in " << fontDir.string() << " (add .ttf files; text will not render)\n";
    }

    m.context = Rml::CreateContext("game", Rml::Vector2i(m.width, m.height));
    if (!m.context) {
        std::cerr << "[SAGE][UI] Could not create the UI context (game UI disabled)\n";
        shutdown();
        return false;
    }
    m.renderer->SetViewport(m.width, m.height);
    m.applyScale();
    m.ready = true;
    std::cout << "[SAGE][UI] RmlUi " << Rml::GetVersion() << " ready (" << fonts << " font file(s))\n";
    return true;
}

void GameUI::shutdown() {
    Impl& m = *m_impl;
    if (!m.system && !m.renderer) return;
    m.docs.clear();
    if (m.context) Rml::RemoveContext("game");
    m.context = nullptr;
    if (m.ready || m.system) Rml::Shutdown();
    m.renderer.reset();
    m.system.reset();
    RmlGL3::Shutdown();
    m.ready = false;
}

bool GameUI::processEvent(const void* sdlEvent) {
    Impl& m = *m_impl;
    if (!m.ready || !sdlEvent) return false;
    SDL_Event ev = *static_cast<const SDL_Event*>(sdlEvent);
    // Gamepad menu navigation: the D-pad and left stick move focus like the arrow keys,
    // A presses the focused button (Enter). Back/pause is handled by the game's script.
    const auto key = [&](Rml::Input::KeyIdentifier k) {
        m.ensureFocus();
        m.context->ProcessKeyDown(k, 0);
        m.context->ProcessKeyUp(k, 0);
        return true;
    };
    // A (or Enter) presses the focused button: a real click, so menus behave the same with
    // a mouse, keyboard or gamepad.
    const auto activateFocused = [&]() {
        m.ensureFocus();
        Rml::Element* f = m.context->GetFocusElement();
        if (!f || f->GetTagName() == "body") return false;
        f->Click();
        return true;
    };
    if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER)) {
        m.ensureFocus(); // Focus may still be in a screen that was just hidden (the splash)
        Rml::Element* f = m.context->GetFocusElement();
        if (f && f->GetTagName() == "button") return activateFocused();
    }
    if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        switch (ev.gbutton.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP: return key(Rml::Input::KI_UP);
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return key(Rml::Input::KI_DOWN);
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return key(Rml::Input::KI_LEFT);
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return key(Rml::Input::KI_RIGHT);
        case SDL_GAMEPAD_BUTTON_SOUTH: return activateFocused();
        default: return false;
        }
    }
    if (ev.type == SDL_EVENT_GAMEPAD_AXIS_MOTION &&
        (ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX || ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY)) {
        // One step each time the stick crosses 60% (and must come back below 30% first).
        const float v = static_cast<float>(ev.gaxis.value) / 32767.0f;        int& zone = (ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX) ? m.stickZoneX : m.stickZoneY;
        const int now = v > 0.6f ? 1 : (v < -0.6f ? -1 : (std::abs(v) < 0.3f ? 0 : zone));
        if (now != zone) {
            zone = now;
            if (now != 0) {
                if (ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX) return key(now > 0 ? Rml::Input::KI_RIGHT : Rml::Input::KI_LEFT);
                return key(now > 0 ? Rml::Input::KI_DOWN : Rml::Input::KI_UP);
            }
        }
        return false;
    }
    const bool propagate = RmlSDL::InputEventHandler(m.context, m.window, ev);
    return !propagate;
}

void GameUI::setViewport(int width, int height) {
    Impl& m = *m_impl;
    m.width = std::max(width, 1);
    m.height = std::max(height, 1);
    if (!m.ready) return;
    m.context->SetDimensions(Rml::Vector2i(m.width, m.height));
    m.renderer->SetViewport(m.width, m.height);
    m.applyScale();
}

void GameUI::setScale(float uiScale) {
    Impl& m = *m_impl;
    uiScale = std::clamp(uiScale, 0.5f, 3.0f);
    if (uiScale == m.uiScale) return;
    m.uiScale = uiScale;
    m.applyScale();
}

void GameUI::update() {
    if (m_impl->ready) m_impl->context->Update();
}

void GameUI::render() {
    Impl& m = *m_impl;
    if (!m.ready) return;
    bool anyVisible = false;
    for (const auto& [id, doc] : m.docs) anyVisible |= doc.visible;
    if (!anyVisible) return; // Nothing to draw: skip the render layers entirely
    m.renderer->BeginFrame();
    m.context->Render();
    m.renderer->EndFrame();
}

void GameUI::checkHotReload() {
    Impl& m = *m_impl;
    if (!m.ready) return;
    bool changed = false;
    for (auto& [id, doc] : m.docs) changed |= Impl::newestStamp(doc.file) != doc.stamp;
    if (!changed) return;
    reloadDocuments();
}

void GameUI::reloadDocuments() {
    Impl& m = *m_impl;
    if (!m.ready || m.docs.empty()) return;
    // Style sheets are cached by file: clear the caches, then reload every open document so
    // shared .rcss changes apply everywhere.
    Rml::Factory::ClearStyleSheetCache();
    Rml::Factory::ClearTemplateCache();
    for (auto& [id, doc] : m.docs) {
        if (doc.element) doc.element->Close();
        doc.element = m.context->LoadDocument(doc.file.string());
        doc.stamp = Impl::newestStamp(doc.file);
        if (!doc.element) continue;
        m.listen(doc.element);
        if (doc.visible) doc.element->Show(doc.modal ? Rml::ModalFlag::Modal : Rml::ModalFlag::None);
    }
    ++m.reloads;
    std::cout << "[SAGE][UI] Reloaded " << m.docs.size() << " UI document(s)\n";
}

void GameUI::setLocalization(const Localization* localization) {
    m_impl->localization = localization;
    if (m_impl->system) m_impl->system->localization = localization;
}

std::uint64_t GameUI::reloadCount() const { return m_impl->reloads; }

int GameUI::open(const std::string& path) {
    Impl& m = *m_impl;
    if (!m.ready) return 0;
    const fs::path file = m.resolve(path);
    std::error_code ec;
    if (!fs::exists(file, ec)) {
        std::cerr << "[SAGE][UI] Document not found: " << file.string() << "\n";
        return 0;
    }
    Rml::ElementDocument* d = m.context->LoadDocument(file.string());
    if (!d) {
        std::cerr << "[SAGE][UI] Could not load " << file.string() << " (see the errors above)\n";
        return 0;
    }
    m.listen(d);
    const int id = m.nextId++;
    m.docs[id] = {d, path, file, Impl::newestStamp(file), false, false};
    return id;
}

void GameUI::close(int document) {
    Impl& m = *m_impl;
    const auto it = m.docs.find(document);
    if (it == m.docs.end()) return;
    if (it->second.element) it->second.element->Close();
    m.docs.erase(it);
}

void GameUI::closeAll() {
    Impl& m = *m_impl;
    for (auto& [id, doc] : m.docs)
        if (doc.element) doc.element->Close();
    m.docs.clear();
    m.events.clear();
}

void GameUI::show(int document, bool modal) {
    Impl& m = *m_impl;
    const auto it = m.docs.find(document);
    if (it == m.docs.end() || !it->second.element) return;
    it->second.visible = true;
    it->second.modal = modal;
    it->second.element->Show(modal ? Rml::ModalFlag::Modal : Rml::ModalFlag::None);
    m.ensureFocus();
}

void GameUI::hide(int document) {
    Impl& m = *m_impl;
    const auto it = m.docs.find(document);
    if (it == m.docs.end() || !it->second.element) return;
    it->second.visible = false;
    it->second.element->Hide();
    m.ensureFocus(); // Hand keyboard/gamepad focus to the screen that is now on top
}

bool GameUI::isVisible(int document) const {
    const auto it = m_impl->docs.find(document);
    return it != m_impl->docs.end() && it->second.visible;
}

bool GameUI::setText(int document, const std::string& elementId, const std::string& text) {
    Rml::Element* e = m_impl->element(document, elementId);
    if (!e) return false;
    e->SetInnerRML(Rml::StringUtilities::EncodeRml(text));
    return true;
}

bool GameUI::setRml(int document, const std::string& elementId, const std::string& rml) {
    Rml::Element* e = m_impl->element(document, elementId);
    if (!e) return false;
    e->SetInnerRML(rml);
    return true;
}

bool GameUI::setAttribute(int document, const std::string& elementId, const std::string& name, const std::string& value) {
    Rml::Element* e = m_impl->element(document, elementId);
    if (!e) return false;
    e->SetAttribute(name, value);
    return true;
}

bool GameUI::setClass(int document, const std::string& elementId, const std::string& className, bool enabled) {
    Rml::Element* e = m_impl->element(document, elementId);
    if (!e) return false;
    e->SetClass(className, enabled);
    return true;
}

bool GameUI::setStyle(int document, const std::string& elementId, const std::string& property, const std::string& value) {
    Rml::Element* e = m_impl->element(document, elementId);
    if (!e) return false;
    return e->SetProperty(property, value);
}

std::string GameUI::getValue(int document, const std::string& elementId) const {
    Rml::Element* e = m_impl->element(document, elementId);
    auto* control = dynamic_cast<Rml::ElementFormControl*>(e);
    if (!control) return "";
    if (control->GetAttribute<Rml::String>("type", "") == "checkbox") return control->HasAttribute("checked") ? "true" : "false";
    return control->GetValue();
}

bool GameUI::setValue(int document, const std::string& elementId, const std::string& value) {
    Rml::Element* e = m_impl->element(document, elementId);
    auto* control = dynamic_cast<Rml::ElementFormControl*>(e);
    if (!control) return false;
    if (control->GetAttribute<Rml::String>("type", "") == "checkbox") {
        if (value == "true") control->SetAttribute("checked", "");
        else control->RemoveAttribute("checked");
    } else {
        control->SetValue(value);
    }
    return true;
}

bool GameUI::focus(int document, const std::string& elementId) {
    Rml::Element* e = m_impl->element(document, elementId);
    return e && e->Focus();
}

std::string GameUI::focusedDescription() const {
    if (!m_impl->ready) return "";
    Rml::Element* f = m_impl->context->GetFocusElement();
    if (!f) return "";
    const std::string what = f->HasAttribute("data-action") ? f->GetAttribute<Rml::String>("data-action", "")
                           : (!f->GetId().empty() ? f->GetId() : f->GetTagName());
    return std::to_string(m_impl->idOf(f->GetOwnerDocument())) + ":" + what;
}

std::vector<GameUIEvent> GameUI::drainEvents() {
    std::vector<GameUIEvent> out;
    out.swap(m_impl->events);
    return out;
}

bool GameUI::wantsMouse() const {
    return m_impl->ready && m_impl->context->IsMouseInteracting();
}

} // namespace sage
