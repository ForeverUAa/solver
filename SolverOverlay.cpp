#include "SolverOverlay.hpp"

#include <sstream>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <limits>

#include <Geode/utils/file.hpp>
#include <Geode/utils/async.hpp>

using namespace geode::prelude;
using namespace align;

static SolverOverlay* g_overlay = nullptr;

static double num(TextInput* t, double def) {
    if (!t)
        return def;

    try {
        auto s = t->getString();

        if (s.empty())
            return def;

        size_t pos = 0;
        double value = std::stod(s, &pos);

        if (pos != s.size() || !std::isfinite(value))
            return def;

        return value;
    }
    catch (...) {
        return def;
    }
}

static bool validNum(TextInput* t) {
    if (!t)
        return false;

    auto s = t->getString();

    if (s.empty())
        return false;

    try {
        size_t pos = 0;
        double value = std::stod(s, &pos);

        return pos == s.size() && std::isfinite(value);
    }
    catch (...) {
        return false;
    }
}

static bool filled(TextInput* t) {
    return t && !t->getString().empty();
}

SolverOverlay* SolverOverlay::create() {
    auto r = new SolverOverlay();

    if (r && r->initWithColor({0, 0, 0, 190}) && r->init()) {
        r->autorelease();
        return r;
    }

    CC_SAFE_DELETE(r);
    return nullptr;
}

bool SolverOverlay::isOpen() {
    return g_overlay != nullptr;
}

void SolverOverlay::setSearchActive(bool active) {
    // The overlay is a scene sibling above gameplay. Making its own
    // background opaque hides the level while leaving all child controls
    // rendered and interactive.
    if (g_overlay)
        g_overlay->setOpacity(active ? 255 : 190);
}

void SolverOverlay::toggle() {
    if (g_overlay) {
        g_overlay->onClose(nullptr);
        return;
    }

    auto scene = CCDirector::get()->getRunningScene();

    if (!scene || !PlayLayer::get())
        return;

    g_overlay = create();

    if (!g_overlay)
        return;

    scene->addChild(g_overlay, 10000);

    AlignmentSolver::get().setFrozen(true);

    if (auto view = CCEGLView::sharedOpenGLView())
        view->showCursor(true);
}

bool SolverOverlay::init() {
    auto win = CCDirector::get()->getWinSize();

    float cx = win.width / 2.f;
    float cy = win.height / 2.f;

    this->setTouchEnabled(true);
    this->setTouchMode(kCCTouchesOneByOne);
    this->setTouchPriority(-600);

    // Responsive UI scaling

    m_content = CCNode::create();
    this->addChild(m_content);

    float uiScale = std::min({
        1.f,
        (win.width - 24.f) / 520.f,
        (win.height - 24.f) / 610.f
    });

    uiScale = std::max(0.1f, uiScale);

    m_content->setScale(uiScale);
    m_content->setPosition(
        cx * (1.f - uiScale),
        cy * (1.f - uiScale)
    );

    // UI helpers

    auto label = [this](char const* text, float x, float y, float scale = .42f) {
        auto l = CCLabelBMFont::create(text, "bigFont.fnt");

        l->setScale(scale);
        l->setAnchorPoint({0.f, .5f});
        l->setPosition(x, y);

        m_content->addChild(l);

        return l;
    };

    auto input = [this](float x, float y, float width,
                        char const* placeholder,
                        CommonFilter filter = CommonFilter::Float) {
        auto t = TextInput::create(width, placeholder, "chatFont.fnt");

        t->setCommonFilter(filter);
        t->setPosition(x, y);
        t->setScale(.72f);

        m_content->addChild(t);

        return t;
    };

    auto makeToggle = [](CCNode* parent, float x, float y, bool enabled) {
        auto menu = CCMenu::create();
        menu->setPosition(0, 0);

        auto t = CCMenuItemExt::createTogglerWithStandardSprites(
            .42f,
            [](CCMenuItemToggler*) {}
        );

        t->toggle(enabled);
        t->setPosition(x, y);

        menu->addChild(t);
        parent->addChild(menu);

        return t;
    };

    // Title

    auto title = label("Alignment Solver", cx, cy + 245, .7f);
    title->setAnchorPoint({.5f, .5f});

    label(
        "Find inputs that match your target alignment.",
        cx - 250, cy + 220, .34f
    );

    // Target alignment

    label("1. Target alignment", cx - 250, cy + 185, .52f);

    label(
        "Enable the values you want the solver to match.",
        cx - 250, cy + 164, .32f
    );

    char const* names[4] = {
        "X position",
        "Y position",
        "Rotation",
        "Y velocity"
    };

    float rangeY = cy + 130;

    for (int i = 0; i < 4; ++i) {
        float y = rangeY - i * 31.f;

        m_rngEnable[i] = makeToggle(m_content, cx - 230, y, false);

        label(names[i], cx - 210, y, .37f);

        m_rng[i][0] = input(cx + 25, y, 90, "Minimum");
        m_rng[i][1] = input(cx + 130, y, 90, "Maximum");
    }

    // Capture tolerance

    label("Capture tolerance", cx - 250, cy - 18, .35f);

    m_tol = input(cx - 75, cy - 18, 80, "0.01");

    auto captureMenu = CCMenu::create();
    captureMenu->setPosition(0, 0);
    m_content->addChild(captureMenu);

    auto captureButton = ButtonSprite::create(
        "Capture Current Alignment",
        "bigFont.fnt",
        "GJ_button_01.png",
        .65f
    );

    auto captureItem = CCMenuItemExt::createSpriteExtra(
        captureButton,
        [this](CCMenuItemSpriteExtra*) {
            this->onCapture(nullptr);
        }
    );

    captureItem->setPosition(cx + 115, cy - 18);
    captureMenu->addChild(captureItem);

    // Search settings

    label("2. Search settings", cx - 250, cy - 62, .52f);

    label("Start frame", cx - 250, cy - 91, .34f);
    label("End frame", cx - 105, cy - 91, .34f);
    label("Evaluation frame", cx + 40, cy - 91, .34f);

    m_w0 = input(cx - 180, cy - 115, 90, "0", CommonFilter::Int);
    m_w1 = input(cx - 35, cy - 115, 90, "30", CommonFilter::Int);
    m_eval = input(cx + 115, cy - 115, 90, "60", CommonFilter::Int);

    label("Maximum clicks", cx - 250, cy - 150, .34f);

    m_clicks = input(cx - 110, cy - 150, 90, "2", CommonFilter::Int);

    // Advanced settings

    auto advancedMenu = CCMenu::create();
    advancedMenu->setPosition(0, 0);
    m_content->addChild(advancedMenu);

    auto advancedSprite = ButtonSprite::create(
        "Advanced settings",
        "bigFont.fnt",
        "GJ_button_04.png",
        .55f
    );

    auto advancedButton = CCMenuItemExt::createSpriteExtra(
        advancedSprite,
        [this](CCMenuItemSpriteExtra*) {
            m_advancedOpen = !m_advancedOpen;

            if (m_advancedItems)
                m_advancedItems->setVisible(m_advancedOpen);

            if (m_beam)
                m_beam->setVisible(m_advancedOpen);
            if (m_attempts)
                m_attempts->setVisible(m_advancedOpen);
        }
    );

    advancedButton->setPosition(cx + 135, cy - 150);
    advancedMenu->addChild(advancedButton);

    m_advancedItems = CCNode::create();
    m_content->addChild(m_advancedItems);
    m_advancedItems->setVisible(false);

    auto advancedLabel = [this](char const* text, float x, float y,
                                float scale = .34f) {
        auto l = CCLabelBMFont::create(text, "bigFont.fnt");

        l->setScale(scale);
        l->setAnchorPoint({0.f, .5f});
        l->setPosition(x, y);

        m_advancedItems->addChild(l);

        return l;
    };

    advancedLabel("Beam width", cx - 250, cy - 190);

    m_beam = input(cx - 145, cy - 190, 80, "64", CommonFilter::Int);
    m_beam->setVisible(false);

    advancedLabel("Max attempts", cx + 5, cy - 190);
    m_attempts = input(cx + 105, cy - 190, 85, "1000", CommonFilter::Int);
    m_attempts->setVisible(false);

    m_swift = makeToggle(m_advancedItems, cx - 220, cy - 225, true);
    advancedLabel("Swift", cx - 205, cy - 225);

    m_unswift = makeToggle(m_advancedItems, cx - 110, cy - 225, true);
    advancedLabel("Unswift", cx - 95, cy - 225);

    m_double = makeToggle(m_advancedItems, cx + 10, cy - 225, false);
    advancedLabel("Double", cx + 25, cy - 225);

    m_exh = makeToggle(m_advancedItems, cx + 125, cy - 225, false);
    advancedLabel("Exhaustive", cx + 140, cy - 225);

    m_p2 = makeToggle(m_advancedItems, cx - 220, cy - 255, false);
    advancedLabel("Player 2", cx - 205, cy - 255);

    // Main buttons

    auto menu = CCMenu::create();
    menu->setPosition(0, 0);
    m_content->addChild(menu);

    struct Button {
        char const* text;
        void (SolverOverlay::*handler)(CCObject*);
    };

    Button buttons[] = {
        {"Macro", &SolverOverlay::onLoadMacro},
        {"Set Start", &SolverOverlay::onSetStart},
        {"Solve", &SolverOverlay::onSolve},
        {"Stop", &SolverOverlay::onStop},
        {"Copy", &SolverOverlay::onCopy},
        {"Debug", &SolverOverlay::onDebug},
        {"Play", &SolverOverlay::onPlay},
        {"Close", &SolverOverlay::onClose}
    };

    float buttonY = cy - 290;
    float buttonX = cx - 225;

    for (auto const& b : buttons) {
        auto sprite = ButtonSprite::create(
            b.text,
            "bigFont.fnt",
            "GJ_button_04.png",
            .58f
        );

        auto handler = b.handler;

        auto item = CCMenuItemExt::createSpriteExtra(
            sprite,
            [this, handler](CCMenuItemSpriteExtra*) {
                (this->*handler)(nullptr);
            }
        );

        item->setPosition(buttonX, buttonY);
        menu->addChild(item);

        buttonX += 75.f;
    }

    // Status and results

    m_status = label(
        "Ready. Set a start state, configure a target, then Solve.",
        cx - 250, cy - 325, .34f
    );

    m_result = label("", cx - 250, cy - 345, .3f);
    m_result->setAnchorPoint({0, 1});

    m_macroLabel = label("Macro: none", cx - 250, cy - 365, .3f);

    loadSettings();

    this->scheduleUpdate();

    return true;
}

// Saving and loading

void SolverOverlay::saveSettings() {
    // TextInput has no convenient shared change callback here, so compare a
    // compact snapshot each update and write only when a value actually changes.
    std::ostringstream signature;
    auto appendInput = [&signature](TextInput* input) {
        std::string value = input ? input->getString() : std::string{};
        signature << value.size() << ':' << value << ';';
    };
    auto appendToggle = [&signature](CCMenuItemToggler* toggle) {
        signature << (toggle && toggle->isToggled() ? '1' : '0') << ';';
    };

    appendInput(m_w0);
    appendInput(m_w1);
    appendInput(m_eval);
    appendInput(m_clicks);
    appendInput(m_beam);
    appendInput(m_attempts);
    appendInput(m_tol);

    for (int i = 0; i < 4; ++i) {
        appendInput(m_rng[i][0]);
        appendInput(m_rng[i][1]);
        appendToggle(m_rngEnable[i]);
    }

    appendToggle(m_swift);
    appendToggle(m_unswift);
    appendToggle(m_double);
    appendToggle(m_exh);
    appendToggle(m_p2);
    signature << (m_advancedOpen ? '1' : '0');

    std::string currentSignature = signature.str();
    if (currentSignature == m_lastSavedSettings)
        return;

    auto mod = Mod::get();

    auto saveInput = [mod](char const* key, TextInput* input) {
        if (input)
            mod->setSavedValue<std::string>(key, input->getString());
    };

    saveInput("ui-window-start", m_w0);
    saveInput("ui-window-end", m_w1);
    saveInput("ui-eval-frame", m_eval);
    saveInput("ui-max-clicks", m_clicks);
    saveInput("ui-beam-width", m_beam);
    saveInput("ui-max-attempts", m_attempts);
    saveInput("ui-capture-tolerance", m_tol);

    char const* rangeKeys[4][2] = {
        {"ui-x-min", "ui-x-max"},
        {"ui-y-min", "ui-y-max"},
        {"ui-rot-min", "ui-rot-max"},
        {"ui-yvel-min", "ui-yvel-max"}
    };

    for (int i = 0; i < 4; ++i) {
        saveInput(rangeKeys[i][0], m_rng[i][0]);
        saveInput(rangeKeys[i][1], m_rng[i][1]);

        mod->setSavedValue<bool>(
            fmt::format("ui-range-enabled-{}", i),
            m_rngEnable[i]->isToggled()
        );
    }

    mod->setSavedValue<bool>("ui-swift", m_swift->isToggled());
    mod->setSavedValue<bool>("ui-unswift", m_unswift->isToggled());
    mod->setSavedValue<bool>("ui-double", m_double->isToggled());
    mod->setSavedValue<bool>("ui-exhaustive", m_exh->isToggled());
    mod->setSavedValue<bool>("ui-player-two", m_p2->isToggled());
    mod->setSavedValue<bool>("ui-advanced-open", m_advancedOpen);

    m_lastSavedSettings = std::move(currentSignature);
}

void SolverOverlay::loadSettings() {
    auto mod = Mod::get();

    auto loadInput = [mod](char const* key, TextInput* input,
                           char const* fallback) {
        if (input) {
            input->setString(
                mod->getSavedValue<std::string>(key, fallback)
            );
        }
    };

    loadInput("ui-window-start", m_w0, "0");
    loadInput("ui-window-end", m_w1, "30");
    loadInput("ui-eval-frame", m_eval, "60");
    loadInput("ui-max-clicks", m_clicks, "2");
    loadInput("ui-beam-width", m_beam, "64");
    loadInput("ui-max-attempts", m_attempts, "1000");
    loadInput("ui-capture-tolerance", m_tol, "0.01");

    char const* rangeKeys[4][2] = {
        {"ui-x-min", "ui-x-max"},
        {"ui-y-min", "ui-y-max"},
        {"ui-rot-min", "ui-rot-max"},
        {"ui-yvel-min", "ui-yvel-max"}
    };

    for (int i = 0; i < 4; ++i) {
        loadInput(rangeKeys[i][0], m_rng[i][0], "");
        loadInput(rangeKeys[i][1], m_rng[i][1], "");

        m_rngEnable[i]->toggle(
            mod->getSavedValue<bool>(
                fmt::format("ui-range-enabled-{}", i),
                false
            )
        );
    }

    m_swift->toggle(mod->getSavedValue<bool>("ui-swift", true));
    m_unswift->toggle(mod->getSavedValue<bool>("ui-unswift", true));
    m_double->toggle(mod->getSavedValue<bool>("ui-double", false));
    m_exh->toggle(mod->getSavedValue<bool>("ui-exhaustive", false));
    m_p2->toggle(mod->getSavedValue<bool>("ui-player-two", false));

    m_advancedOpen = mod->getSavedValue<bool>(
        "ui-advanced-open", false
    );

    m_advancedItems->setVisible(m_advancedOpen);
    m_beam->setVisible(m_advancedOpen);
    m_attempts->setVisible(m_advancedOpen);
}

// Configuration

SolverConfig SolverOverlay::readConfig() const {
    SolverConfig c;

    c.windowStart = (int)num(m_w0, 0);
    c.windowEnd = (int)num(m_w1, 30);
    c.evalFrame = filled(m_eval)
        ? (int)num(m_eval, c.windowEnd + 1)
        : c.windowEnd + 1;

    c.maxClicks = (int)num(m_clicks, 2);
    c.beamWidth = (size_t)std::max(1.0, num(m_beam, 64));
    c.maxAttempts = (size_t)std::max(1.0, num(m_attempts, 1000));

    c.tps = (int)Mod::get()->getSettingValue<int64_t>("tps");

    c.allowSwift = m_swift->isToggled();
    c.allowUnswift = m_unswift->isToggled();
    c.allowDouble = m_double->isToggled();
    c.exhaustive = m_exh->isToggled();

    return c;
}

Target SolverOverlay::readTarget() const {
    Target t;

    t.usePlayer2 = m_p2->isToggled();

    Range* ranges[4] = {
        &t.x,
        &t.y,
        &t.rotation,
        &t.yVelocity
    };

    for (int i = 0; i < 4; ++i) {
        if (!m_rngEnable[i]->isToggled())
            continue;

        if (!filled(m_rng[i][0]) || !filled(m_rng[i][1]))
            continue;

        ranges[i]->enabled = true;
        ranges[i]->lo = num(m_rng[i][0], 0);
        ranges[i]->hi = num(m_rng[i][1], 0);

        if (i != 2 && ranges[i]->lo > ranges[i]->hi)
            std::swap(ranges[i]->lo, ranges[i]->hi);
    }

    return t;
}

// Actions

void SolverOverlay::onSetStart(CCObject*) {
    saveSettings();

    if (!AlignmentSolver::get().setStart(PlayLayer::get())) {
        m_status->setString("Failed to capture starting state.");
        return;
    }

    m_status->setString("Starting state captured.");
}

void SolverOverlay::onCapture(CCObject*) {
    auto pl = PlayLayer::get();

    if (!pl || !pl->m_player1)
        return;

    auto p = m_p2 && m_p2->isToggled()
        ? (pl->m_player2 ? pl->m_player2 : pl->m_player1)
        : pl->m_player1;

    if (!p) {
        m_status->setString("Selected player does not exist.");
        return;
    }

    double tolerance = num(m_tol, 0.01);

    if (tolerance < 0.0) {
        m_status->setString("Capture tolerance cannot be negative.");
        return;
    }

    double values[4] = {
        p->getPositionX(),
        p->getPositionY(),
        p->getRotation(),
        p->m_yVelocity
    };

    for (int i = 0; i < 4; ++i) {
        m_rng[i][0]->setString(
            fmt::format("{:.6f}", values[i] - tolerance)
        );

        m_rng[i][1]->setString(
            fmt::format("{:.6f}", values[i] + tolerance)
        );

        if (!m_rngEnable[i]->isToggled())
            m_rngEnable[i]->toggle(true);
    }

    saveSettings();

    m_status->setString("Captured current player alignment.");
}

void SolverOverlay::closeForLevelExit() {
    AlignmentSolver::get().clear();

    if (g_overlay) {
        auto* overlay = g_overlay;
        g_overlay = nullptr;
        overlay->removeFromParentAndCleanup(true);
    }

    if (auto view = CCEGLView::sharedOpenGLView())
        view->showCursor(false);
}

void SolverOverlay::onExit() {
    saveSettings();

    if (g_overlay == this) {
        g_overlay = nullptr;

        AlignmentSolver::get().setFrozen(false);

        if (auto view = CCEGLView::sharedOpenGLView())
            view->showCursor(false);
    }

    CCLayerColor::onExit();
}

void SolverOverlay::onSolve(CCObject*) {
    if (AlignmentSolver::get().status().running) {
        m_status->setString("Solver is already running.");
        return;
    }

    log::info("[Align] onSolve callback entered");
    m_status->setString("Solve clicked — reading settings...");
    saveSettings();

    for (int i = 0; i < 4; ++i) {
        if (!m_rngEnable[i]->isToggled())
            continue;

        if (!validNum(m_rng[i][0]) || !validNum(m_rng[i][1])) {
            m_status->setString("Invalid or missing target range value.");
            return;
        }
    }

    if ((filled(m_w0) && !validNum(m_w0)) ||
        (filled(m_w1) && !validNum(m_w1)) ||
        (filled(m_eval) && !validNum(m_eval)) ||
        !validNum(m_clicks) || !validNum(m_beam) || !validNum(m_attempts)) {
        m_status->setString("Invalid search settings.");
        return;
    }

    auto target = readTarget();

    if (!target.x.enabled &&
        !target.y.enabled &&
        !target.rotation.enabled &&
        !target.yVelocity.enabled) {
        m_status->setString("Enable at least one target range.");
        m_statusOverride = "Enable at least one target range (X/Y/Rotation/Y velocity).";
        m_statusOverrideSeconds = 5.f;
        m_status->setString(m_statusOverride.c_str());
        return;
    }

    auto config = readConfig();

    log::debug("[Align] Solve clicked start={} end={} eval={} tx={} ty={} trot={} tyvel={}",
        config.windowStart, config.windowEnd, config.evalFrame,
        target.x.enabled, target.y.enabled, target.rotation.enabled, target.yVelocity.enabled);

    m_status->setString("Starting solver... validating state and search window.");

    log::info("[Align] Calling begin start={} end={} eval={}",
        config.windowStart, config.windowEnd, config.evalFrame);

    bool started = AlignmentSolver::get().begin(
        PlayLayer::get(), config, target
    );

    log::info("[Align] begin result={} message={}",
        started, AlignmentSolver::get().status().message);

    if (!started) {
        m_status->setString(
            AlignmentSolver::get().status().message.c_str()
        );
        return;
    }

    m_status->setString("Solving — preparing start state...");
}

void SolverOverlay::onStop(CCObject*) {
    AlignmentSolver::get().stop(PlayLayer::get());
}

void SolverOverlay::onCopy(CCObject*) {
    geode::utils::clipboard::write(
        AlignmentSolver::get().macroText()
    );

    m_status->setString("Result copied.");
}

void SolverOverlay::onDebug(CCObject*) {
    saveSettings();

    auto config = readConfig();
    auto target = readTarget();
    auto& solver = AlignmentSolver::get();
    auto const& status = solver.status();
    auto pl = PlayLayer::get();

    std::ostringstream out;
    out << std::boolalpha << std::setprecision(12);
    out << "=== ALIGNMENT SOLVER FULL DEBUG ===\\n";
    out << "Build diagnostics generated from live in-memory state.\\n\\n";

    auto writeInput = [&](char const* name, TextInput* input) {
        out << name << ": " << (input ? input->getString() : "<null>") << "\\n";
    };
    out << "[UI RAW INPUTS]\\n";
    writeInput("Window start", m_w0);
    writeInput("Window end", m_w1);
    writeInput("Evaluation frame", m_eval);
    writeInput("Maximum clicks", m_clicks);
    writeInput("Beam width", m_beam);
    writeInput("Maximum attempts", m_attempts);
    writeInput("Capture tolerance", m_tol);
    for (int i = 0; i < 4; ++i) {
        out << "Range " << i << " enabled: " << m_rngEnable[i]->isToggled() << "\\n";
        writeInput("  minimum", m_rng[i][0]);
        writeInput("  maximum", m_rng[i][1]);
    }

    out << "\\n[UI TOGGLES]\\n"
        << "Swift: " << m_swift->isToggled() << "\\n"
        << "Unswift: " << m_unswift->isToggled() << "\\n"
        << "Double: " << m_double->isToggled() << "\\n"
        << "Exhaustive: " << m_exh->isToggled() << "\\n"
        << "Player 2 target: " << m_p2->isToggled() << "\\n"
        << "Advanced panel open: " << m_advancedOpen << "\\n";

    out << "\\n[PARSED CONFIG]\\n"
        << "windowStart: " << config.windowStart << "\\n"
        << "windowEnd: " << config.windowEnd << "\\n"
        << "evalFrame (UI): " << config.evalFrame << "\\n"
        << "maxClicks: " << config.maxClicks << "\\n"
        << "beamWidth: " << config.beamWidth << "\\n"
        << "maxAttempts: " << config.maxAttempts << "\\n"
        << "maxNodes: " << config.maxNodes << "\\n"
        << "TPS: " << config.tps << "\\n"
        << "randomSeed (configured): " << config.randomSeed << "\\n"
        << "allowSwift: " << config.allowSwift << "\\n"
        << "allowUnswift: " << config.allowUnswift << "\\n"
        << "allowDouble: " << config.allowDouble << "\\n"
        << "strategy: " << (config.exhaustive ? "Exhaustive" : "Beam") << "\\n";

    auto writeRange = [&](char const* name, Range const& r) {
        out << name << ": enabled=" << r.enabled << ", lo=" << r.lo << ", hi=" << r.hi << "\\n";
    };
    out << "\\n[PARSED TARGET]\\n";
    writeRange("X", target.x);
    writeRange("Y", target.y);
    writeRange("Rotation", target.rotation);
    writeRange("Y velocity", target.yVelocity);
    out << "usePlayer2: " << target.usePlayer2 << "\\n";

    out << "\\n[VALIDATION]\\n"
        << "Start >= 0: " << (config.windowStart >= 0) << "\\n"
        << "End >= start: " << (config.windowEnd >= config.windowStart) << "\\n"
        << "Eval > end: " << (config.evalFrame > config.windowEnd) << "\\n"
        << "Clicks >= 0: " << (config.maxClicks >= 0) << "\\n"
        << "Beam > 0: " << (config.beamWidth > 0) << "\\n"
        << "Attempts > 0: " << (config.maxAttempts > 0) << "\\n"
        << "TPS > 0: " << (config.tps > 0) << "\\n"
        << "Has start snapshot: " << solver.hasStart() << "\\n"
        << "Has macro: " << solver.hasMacro() << "\\n";

    auto const& macro = solver.macroInputs();
    out << "\\n[MACRO]\\n"
        << "Path: " << solver.macroPath().string() << "\\n"
        << "Recording TPS: " << solver.macroTps() << "\\n"
        << "Input count: " << macro.size() << "\\n";
    if (!macro.empty()) {
        int firstFrame = std::numeric_limits<int>::max();
        int lastFrame = std::numeric_limits<int>::min();
        size_t p1 = 0, p2 = 0, button1 = 0, downs = 0, ups = 0;
        for (auto const& input : macro) {
            firstFrame = std::min(firstFrame, input.frame);
            lastFrame = std::max(lastFrame, input.frame);
            input.player2 ? ++p2 : ++p1;
            if (input.button == 1) ++button1;
            input.down ? ++downs : ++ups;
        }
        out << "First frame: " << firstFrame << "\\n"
            << "Last frame: " << lastFrame << "\\n"
            << "Player 1 inputs: " << p1 << "\\n"
            << "Player 2 inputs: " << p2 << "\\n"
            << "Button 1 inputs: " << button1 << "\\n"
            << "Press events: " << downs << "\\n"
            << "Release events: " << ups << "\\n"
            << "All events (frame, button, player2, down):\\n";
        for (size_t i = 0; i < macro.size(); ++i) {
            auto const& input = macro[i];
            out << "  [" << i << "] " << input.frame << ", "
                << input.button << ", " << input.player2 << ", " << input.down << "\\n";
        }
    }

    out << "\\n[SOLVER STATUS]\\n"
        << "message: " << status.message << "\\n"
        << "running: " << status.running << "\\n"
        << "solved: " << status.solved << "\\n"
        << "frozen: " << status.frozen << "\\n"
        << "stepping: " << status.stepping << "\\n"
        << "preparing: " << status.preparing << "\\n"
        << "died: " << status.died << "\\n"
        << "deathReason: " << status.deathReason << "\\n"
        << "deathSimulationFrame: " << status.deathFrame << "\\n"
        << "deathGameProgress: " << status.deathProgress << "\\n"
        << "iterations: " << status.iterations << "\\n"
        << "nodesGenerated: " << status.nodesGenerated << "\\n"
        << "survivingBranches: " << status.survivingBranches << "\\n"
        << "duplicateCandidates: " << status.duplicateCandidates << "\\n"
        << "mutationsAttempted: " << status.mutationsAttempted << "\\n"
        << "mutationsAccepted: " << status.mutationsAccepted << "\\n"
        << "mutationsRejected: " << status.mutationsRejected << "\\n"
        << "scoreImprovements: " << status.scoreImprovements << "\\n"
        << "randomSeedUsed: " << status.randomSeed << "\\n"
        << "stagnantGenerations: " << status.stagnantGenerations << "\\n"
        << "bestScore: " << status.bestScore << "\\n"
        << "generationBestScore: " << status.generationBestScore << "\\n"
        << "bestGeneration: " << status.bestGeneration << "\\n"
        << "bestPositionValid: " << status.bestPositionValid << "\\n"
        << "bestX: " << status.bestX << "\\n"
        << "bestY: " << status.bestY << "\\n"
        << "bestRotation: " << status.bestRotation << "\\n"
        << "bestYVelocity: " << status.bestYVelocity << "\\n"
        << "bestCandidateActions: " << status.bestCandidateActions << "\\n"
        << "elapsedSeconds: " << status.elapsedSeconds << "\\n"
        << "generationCounter (NOT simulation frame): " << status.currentFrame << "\\n"
        << "gameProgress: " << status.progress << "\\n"
        << "simulationFrame: " << status.relativeProgress << "\\n"
        << "beamSize: " << status.beamSize << "\\n"
        << "nextSize: " << status.nextSize << "\\n"
        << "beamIndex: " << status.beamIndex << "\\n"
        << "lastProgressBefore: " << status.lastProgressBefore << "\\n"
        << "lastProgressAfter: " << status.lastProgressAfter << "\\n"
        << "lastStepQueuedEvents: " << status.lastStepQueuedEvents << "\\n";

    out << "\\n[GAME / LIVE PLAYER STATE]\\n"
        << "PlayLayer exists: " << (pl != nullptr) << "\\n";
    auto writePlayer = [&](char const* name, PlayerObject* p) {
        out << name << " exists: " << (p != nullptr) << "\\n";
        if (!p) return;
        out << "  position: (" << p->getPositionX() << ", " << p->getPositionY() << ")\\n"
            << "  rotation: " << p->getRotation() << "\\n"
            << "  yVelocity: " << p->m_yVelocity << "\\n"
            << "  xVelocity(platformer): " << p->m_platformerXVelocity << "\\n"
            << "  playerSpeed: " << p->m_playerSpeed << "\\n"
            << "  gravity: " << p->m_gravity << "\\n"
            << "  gravityMod: " << p->m_gravityMod << "\\n"
            << "  upsideDown: " << p->m_isUpsideDown << "\\n"
            << "  onGround: " << p->m_isOnGround << "\\n"
            << "  holdingButton1: " << p->m_holdingButtons[1] << "\\n"
            << "  onSlope: " << p->m_isOnSlope << "\\n"
            << "  wasOnSlope: " << p->m_wasOnSlope << "\\n"
            << "  slopeVelocity: " << p->m_slopeVelocity << "\\n"
            << "  dashing: " << p->m_isDashing << "\\n"
            << "  ship: " << p->m_isShip << "\\n"
            << "  bird: " << p->m_isBird << "\\n"
            << "  ball: " << p->m_isBall << "\\n"
            << "  dart: " << p->m_isDart << "\\n"
            << "  robot: " << p->m_isRobot << "\\n"
            << "  spider: " << p->m_isSpider << "\\n"
            << "  swing: " << p->m_isSwing << "\\n"
            << "  goingLeft: " << p->m_isGoingLeft << "\\n"
            << "  sideways: " << p->m_isSideways << "\\n"
            << "  fallSpeed: " << p->m_fallSpeed << "\\n"
            << "  reverseSpeed: " << p->m_maybeReverseSpeed << "\\n"
            << "  reverseRelated: " << p->m_reverseRelated << "\\n";
    };
    if (pl) {
        out << "Game progress: " << pl->m_gameState.m_currentProgress << "\\n"
            << "Dual mode: " << pl->m_gameState.m_isDualMode << "\\n"
            << "Random seed: " << pl->m_randomSeed << "\\n"
            << "Replay random seed: " << pl->m_replayRandSeed << "\\n";
        writePlayer("Player 1", pl->m_player1);
        writePlayer("Player 2", pl->m_player2);
    }

    out << "\\n[NOTES]\\n"
        << "generationCounter is a search generation, not a simulation frame.\\n"
        << "simulationFrame is the number of successful simulated updates since the captured start.\\n"
        << "deathSimulationFrame is captured at the first death notification.\\n"
        << "The live game state above may differ from the last candidate because the solver restores checkpoints between candidates.\\n"
        << "\\n=== END DEBUG ===\\n";

    geode::utils::clipboard::write(out.str());
    m_status->setString("Full debug report copied to clipboard.");
}

void SolverOverlay::onPlay(CCObject*) {
    AlignmentSolver::get().startAutoPlay(PlayLayer::get());

    onClose(nullptr);
}

void SolverOverlay::onClose(CCObject*) {
    saveSettings();

    auto& solver = AlignmentSolver::get();

    solver.stop(PlayLayer::get(), "Closed");
    solver.setFrozen(false);

    g_overlay = nullptr;

    if (auto view = CCEGLView::sharedOpenGLView())
        view->showCursor(false);

    this->removeFromParentAndCleanup(true);
}

// Update

void SolverOverlay::update(float dt) {
    // Persist every configuration edit automatically. saveSettings() skips
    // the actual writes unless an input or toggle changed.
    saveSettings();

    auto& solver = AlignmentSolver::get();

    auto const& status = solver.status();

    if (m_statusOverrideSeconds > 0.f) {
        m_statusOverrideSeconds -= dt;
        m_status->setString(m_statusOverride.c_str());
        m_result->setString(solver.describe().c_str());
        return;
    }

    m_status->setString(
        fmt::format(
            "{} | Attempts: {} | Accepted: {} | Best: {:.4f} | {:.1f}s",
            status.message,
            status.mutationsAttempted,
            status.mutationsAccepted,
            status.bestScore > 1e17 ? 0.0 : status.bestScore,
            status.elapsedSeconds
        ).c_str()
    );

    m_result->setString(solver.describe().c_str());
}

void SolverOverlay::onLoadMacro(CCObject*) {
    m_status->setString("Choose a replay or macro file...");

    geode::async::spawn(
        geode::utils::file::pick(
            geode::utils::file::PickMode::OpenFile,
            geode::utils::file::FilePickOptions {
                .defaultPath = std::filesystem::current_path(),
                .filters = {
                    geode::utils::file::FilePickOptions::Filter {
                        "Replay and Macro Files",
                        {"*.gdr2", "*.gdr", "*.gdr.json", "*.echo", "*.ech", "*.txt", "*.json", "*.replay", "*"}
                    }
                }
            }
        ),
        [this](geode::utils::file::PickResult result) {
            if (!result.isOk()) {
                m_status->setString("Could not open the file picker.");
                return;
            }

            auto path = result.unwrap();
            if (!path.has_value()) {
                m_status->setString("Macro selection cancelled.");
                return;
            }

            if (!AlignmentSolver::get().loadMacro(path.value())) {
                m_status->setString(AlignmentSolver::get().status().message.c_str());
                return;
            }

            m_macroLabel->setString(
                fmt::format("Macro: {} ({} inputs)",
                    path->filename().string(),
                    AlignmentSolver::get().macroInputCount()).c_str()
            );
            m_status->setString("Macro loaded. Set Start, then Solve.");
        }
    );
}
