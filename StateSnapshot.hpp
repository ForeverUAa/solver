#pragma once

#include <Geode/Geode.hpp>

namespace align {

class StateSnapshot {
public:
    struct PlayerState {
        cocos2d::CCPoint pos{};
        float rotation = 0.f;
        double yVelocity = 0.0;
        float playerSpeed = 0.f;
        float gravityMod = 0.f;
        double gravity = 0.0;
        bool upsideDown = false;
        bool onGround = false;
        bool holding = false;
        bool ship = false;
        bool bird = false;
        bool ball = false;
        bool dart = false;
        bool robot = false;
        bool spider = false;
        bool swing = false;
        bool goingLeft = false;
        bool sideways = false;
        bool dashing = false;
        bool onSlope = false;
        bool wasOnSlope = false;
        float slopeVelocity = 0.f;
        double platformerXVelocity = 0.0;
        double fallSpeed = 0.0;
        double reverseSpeed = 0.0;
        int reverseRelated = 0;
    };

    static StateSnapshot capture(PlayLayer* playLayer);

    bool restore(PlayLayer* playLayer) const;
    void release();

    bool valid() const { return m_checkpoint != nullptr; }
    int progress() const { return m_progress; }
    bool held() const { return m_player1.holding; }

private:
    static PlayerState grab(PlayerObject* player);

    geode::Ref<CheckpointObject> m_checkpoint;
    int m_progress = 0;
    bool m_dual = false;
    GJGameState m_gameState{};
    PlayerState m_player1{};
    PlayerState m_player2{};
    uint64_t m_randomSeed = 0;
    uint64_t m_replayRandSeed = 0;
    mutable bool m_restoreMismatchLogged = false;
    mutable bool m_restoreChecked = false;
};

} // namespace align
