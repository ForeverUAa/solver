#include <Geode/Geode.hpp>
#include <chrono>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/FMODAudioEngine.hpp>

#include "AlignmentSolver.hpp"
#include "SolverOverlay.hpp"

using namespace geode::prelude;

// --- PlayLayer hooks ---

class $modify(AlignPlayLayer, PlayLayer) {
    // Headless death: no explosion, no reset, no audio/particles, just a flag.
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        auto& solver = align::AlignmentSolver::get();

        if (solver.isStepping()) {
            log::debug("[Align] Step death at progress {}", m_gameState.m_currentProgress);
            solver.markDead();
            return;
        }

        PlayLayer::destroyPlayer(player, object);
    }

    // A candidate that reaches the level end is invalid. Do not run the
    // completion sequence or allow the search to jump to the end screen.
    void levelComplete() {
        auto& solver = align::AlignmentSolver::get();
        // Completion can be deferred until the update after the portal
        // collision, so checking only isStepping() can miss it.
        if (solver.frozen() && solver.status().running) {
            solver.markDead();
            log::debug("[Align] Candidate rejected: reached level end");
            return;
        }

        PlayLayer::levelComplete();
    }

    // Close the overlay before the level and its objects are destroyed.
    void onQuit() {
        SolverOverlay::closeForLevelExit();
        align::AlignmentSolver::get().clear();
        PlayLayer::onQuit();
    }
};

// --- PauseLayer hook: add "Align" button to pause menu ---

class $modify(AlignPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();

        auto* menu = CCMenu::create();
        auto win = cocos2d::CCDirector::get()->getWinSize();
        menu->setPosition(win.width - 55.f, win.height - 35.f);

        auto* sprite = ButtonSprite::create(
            "Align", "bigFont.fnt", "GJ_button_05.png", .65f
        );

        auto* button = CCMenuItemExt::createSpriteExtra(
            sprite,
            [](CCMenuItemSpriteExtra*) {
                if (PlayLayer::get())
                    SolverOverlay::toggle();
            }
        );

        button->setScale(.9f);
        button->setPosition({0.f, 0.f});
        menu->addChild(button);
        this->addChild(menu, 10000);

        // Keep this button independent of the native resume button.
        // Opening the overlay is safe as the pause layer remains in the scene.
    }
};

// --- GJBaseGameLayer hooks: freeze live world & inject solved inputs ---

class $modify(AlignGJBGL, GJBaseGameLayer) {
    void update(float dt) {
        auto& solver = align::AlignmentSolver::get();

        if (auto* play = PlayLayer::get();
            play && static_cast<GJBaseGameLayer*>(play) == this) {
            if (solver.frozen() && !solver.isStepping()) {
                // Keep the game frozen and throttle candidate work to 30 Hz.
                // The black overlay hides the live level while search runs.
                static auto lastSolverTick = std::chrono::steady_clock::time_point{};
                auto now = std::chrono::steady_clock::now();
                if (now - lastSolverTick >= std::chrono::milliseconds(33)) {
                    lastSolverTick = now;
                    solver.tick(play, 2.0);
                }
                return;
            }
        }

        GJBaseGameLayer::update(dt);

        if (auto* play = PlayLayer::get();
            play && static_cast<GJBaseGameLayer*>(play) == this) {
            solver.onGameUpdate();
        }
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        if (auto* play = PlayLayer::get();
            play && static_cast<GJBaseGameLayer*>(play) == this) {
            align::AlignmentSolver::get().autoPlayInject(play);
        }

        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
    }
};

// --- FMODAudioEngine hook ---

class $modify(AlignAudio, FMODAudioEngine) {
    int playEffect(gd::string path, float speed, float p2, float volume) {
        if (align::AlignmentSolver::get().isStepping())
            return 0;

        return FMODAudioEngine::playEffect(path, speed, p2, volume);
    }
};
