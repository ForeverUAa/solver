#include "StateSnapshot.hpp"

using namespace geode::prelude;

namespace align {

StateSnapshot::PlayerState StateSnapshot::grab(PlayerObject* player) {
    PlayerState state;

    if (!player)
        return state;

    state.pos = player->getPosition();
    state.rotation = player->getRotation();
    state.yVelocity = player->m_yVelocity;
    state.playerSpeed = player->m_playerSpeed;
    state.gravityMod = player->m_gravityMod;
    state.gravity = player->m_gravity;
    state.upsideDown = player->m_isUpsideDown;
    state.onGround = player->m_isOnGround;
    state.holding = player->m_holdingButtons[1];
    state.ship = player->m_isShip;
    state.bird = player->m_isBird;
    state.ball = player->m_isBall;
    state.dart = player->m_isDart;
    state.robot = player->m_isRobot;
    state.spider = player->m_isSpider;
    state.swing = player->m_isSwing;
    state.goingLeft = player->m_isGoingLeft;
    state.sideways = player->m_isSideways;
    state.dashing = player->m_isDashing;
    state.onSlope = player->m_isOnSlope;
    state.wasOnSlope = player->m_wasOnSlope;
    state.slopeVelocity = player->m_slopeVelocity;
    state.platformerXVelocity = player->m_platformerXVelocity;
    state.fallSpeed = player->m_fallSpeed;
    state.reverseSpeed = player->m_maybeReverseSpeed;
    state.reverseRelated = player->m_reverseRelated;

    return state;
}

void StateSnapshot::apply(PlayerObject* player, PlayerState const& state) {
    if (!player)
        return;

    player->setPosition(state.pos);
    player->setRotation(state.rotation);
    player->m_yVelocity = state.yVelocity;
    player->m_playerSpeed = state.playerSpeed;
    player->m_gravityMod = state.gravityMod;
    player->m_gravity = state.gravity;
    player->m_isUpsideDown = state.upsideDown;
    player->m_isOnGround = state.onGround;
    player->m_holdingButtons[1] = state.holding;
    player->m_isShip = state.ship;
    player->m_isBird = state.bird;
    player->m_isBall = state.ball;
    player->m_isDart = state.dart;
    player->m_isRobot = state.robot;
    player->m_isSpider = state.spider;
    player->m_isSwing = state.swing;
    player->m_isGoingLeft = state.goingLeft;
    player->m_isSideways = state.sideways;
    player->m_isDashing = state.dashing;
    player->m_isOnSlope = state.onSlope;
    player->m_wasOnSlope = state.wasOnSlope;
    player->m_slopeVelocity = state.slopeVelocity;
    player->m_platformerXVelocity = state.platformerXVelocity;
    player->m_fallSpeed = state.fallSpeed;
    player->m_maybeReverseSpeed = state.reverseSpeed;
    player->m_reverseRelated = state.reverseRelated;
}

StateSnapshot StateSnapshot::capture(PlayLayer* playLayer) {
    StateSnapshot snapshot;

    if (!playLayer || !playLayer->m_player1)
        return snapshot;

    snapshot.m_checkpoint = playLayer->createCheckpoint();

    if (!snapshot.m_checkpoint)
        return snapshot;

    snapshot.m_progress = playLayer->m_gameState.m_currentProgress;
    snapshot.m_dual = playLayer->m_gameState.m_isDualMode;
    snapshot.m_gameState = playLayer->m_gameState;
    snapshot.m_gameState.m_currentProgress = snapshot.m_progress;
    snapshot.m_randomSeed = playLayer->m_randomSeed;
    snapshot.m_replayRandSeed = playLayer->m_replayRandSeed;
    snapshot.m_player1 = grab(playLayer->m_player1);

    if (snapshot.m_dual && playLayer->m_player2)
        snapshot.m_player2 = grab(playLayer->m_player2);

    log::debug("[Align] Snapshot captured at progress {} (dual={})",
        snapshot.m_progress, snapshot.m_dual);

    return snapshot;
}

bool StateSnapshot::restore(PlayLayer* playLayer) const {
    if (!playLayer || !m_checkpoint)
        return false;

    playLayer->loadFromCheckpoint(m_checkpoint);

    if (!playLayer->m_player1)
        return false;

    playLayer->m_gameState = m_gameState;
    playLayer->m_gameState.m_currentProgress = m_progress;
    playLayer->m_randomSeed = m_randomSeed;
    playLayer->m_replayRandSeed = m_replayRandSeed;

    apply(playLayer->m_player1, m_player1);

    if (m_dual) {
        if (!playLayer->m_gameState.m_isDualMode || !playLayer->m_player2)
            return false;

        apply(playLayer->m_player2, m_player2);
    }

    log::debug("[Align] Snapshot restored at progress {} (P1 {}, {})",
        m_progress,
        playLayer->m_player1->getPositionX(),
        playLayer->m_player1->getPositionY());

    return true;
}

void StateSnapshot::release() {
    m_checkpoint = nullptr;
}

} // namespace align
