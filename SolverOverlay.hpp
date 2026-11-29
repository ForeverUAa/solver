#pragma once

#include <Geode/Geode.hpp>
#include <Geode/ui/TextInput.hpp>
#include "AlignmentSolver.hpp"

class SolverOverlay : public cocos2d::CCLayerColor {
public:
    static void closeForLevelExit();

protected:
    void onExit() override;

public:
    static SolverOverlay* create();
    static void toggle();
    static bool isOpen();
    static void setSearchActive(bool active);

protected:
    bool init() override;
    void update(float dt) override;

    bool ccTouchBegan(cocos2d::CCTouch*, cocos2d::CCEvent*) override {
        return true;
    }

    void onSetStart(cocos2d::CCObject*);
    void onLoadMacro(cocos2d::CCObject*);
    void onCapture(cocos2d::CCObject*);
    void onSolve(cocos2d::CCObject*);
    void onStop(cocos2d::CCObject*);
    void onCopy(cocos2d::CCObject*);
    void onDebug(cocos2d::CCObject*);
    void onPlay(cocos2d::CCObject*);
    void onClose(cocos2d::CCObject*);

    void saveSettings();
    void loadSettings();

    align::SolverConfig readConfig() const;
    align::Target readTarget() const;

    cocos2d::CCNode* m_content{};

    geode::TextInput
        *m_w0{},
        *m_w1{},
        *m_eval{},
        *m_clicks{},
        *m_beam{},
        *m_attempts{},
        *m_tol{};

    geode::TextInput* m_rng[4][2]{};

    CCMenuItemToggler* m_rngEnable[4]{};

    CCMenuItemToggler
        *m_swift{},
        *m_unswift{},
        *m_double{},
        *m_exh{},
        *m_p2{};

    cocos2d::CCNode* m_advancedItems{};

    cocos2d::CCLabelBMFont
        *m_status{},
        *m_result{},
        *m_macroLabel{};

    bool m_advancedOpen = false;
    std::string m_lastSavedSettings;
    std::string m_statusOverride;
    float m_statusOverrideSeconds = 0.f;
};
