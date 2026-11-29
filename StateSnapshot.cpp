#include "StateSnapshot.hpp"

#include <cmath>
#include <string>

using namespace geode::prelude;

namespace align {

static bool closeTo(double actual, double expected) {
    return std::isfinite(actual) &&
           std::isfinite(expected) &&
           std::abs(actual - expected) <= 1e-3;
}

static bool matchesCheckpointState(
    PlayerObject* player,
    StateSnapshot::PlayerState const& expected,
    std::string& mismatch
) {
    if (!player) {
        mismatch = "player missing";
        return false;
    }

    auto check = [&](bool matches, char const* field) {
        if (!matches && mismatch.empty())
            mismatch = field;
    };

    auto const position = player->getPosition();

    check(closeTo(position.x, expected.pos.x), "position.x");
    check(closeTo(position.y, expected.pos.y), "position.y");
    check(closeTo(player->getRotation(), expected.rotation), "rotation");
    check(closeTo(player->m_yVelocity, expected.yVelocity), "yVelocity");
    check(closeTo(player->m_playerSpeed, expected.playerSpeed), "playerSpeed");
    check(closeTo(player->m_gravityMod, expected.gravityMod), "gravityMod");
    check(closeTo(player->m_gravity, expected.gravity), "gravity");

    check(player->m_isUpsideDown == expected.upsideDown, "upsideDown");
    check(player->m_isOnGround == expected.onGround, "onGround");
    check(player->m_isShip == expected.ship, "ship");
    check(player->m_isBird == expected.bird, "bird");
    check(player->m_isBall == expected.ball, "ball");
    check(player->m_isDart == expected.dart, "dart");
    check(player->m_isRobot == expected.robot, "robot");
    check(player->m_isSpider == expected.spider, "spider");
    check(player->m_isSwing == expected.swing, "swing");
    check(player->m_isGoingLeft == expected.goingLeft, "goingLeft");
    check(player->m_isSideways == expected.sideways, "sideways");
    check(player->m_isDashing == expected.dashing, "dashing");
    check(player->m_isOnSlope == expected.onSlope, "onSlope");
    check(player->m_wasOnSlope == expected.wasOnSlope, "wasOnSlope");

    check(closeTo(player->m_slopeVelocity, expected.slopeVelocity), "slopeVelocity");
    check(closeTo(player->m_platformerXVelocity, expected.platformerXVelocity),
          "platformerXVelocity");
    check(closeTo(player->m_fallSpeed, expected.fallSpeed), "fallSpeed");
    check(closeTo(player->m_maybeReverseSpeed, expected.reverseSpeed), "reverseSpeed");
    check(player->m_reverseRelated == expected.reverseRelated, "reverseRelated");

    // loadFromCheckpoint intentionally runs releaseButton as part of native
    // restoration, so the held-input bit is not treated as a parity failure.
    return mismatch.empty();
}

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

    // Let Geometry Dash restore PlayerObject through its native checkpoint
    // path. loadFromCheckpoint performs mode switches, gravity changes,
    // dashing restoration and other dependent updates; writing a handful of
    // fields afterward can leave those systems internally inconsistent.
    playLayer->loadFromCheckpoint(m_checkpoint);

    if (!playLayer->m_player1)
        return false;

    playLayer->m_gameState = m_gameState;
    playLayer->m_gameState.m_currentProgress = m_progress;
    playLayer->m_randomSeed = m_randomSeed;
    playLayer->m_replayRandSeed = m_replayRandSeed;

    if (m_dual &&
        (!playLayer->m_gameState.m_isDualMode || !playLayer->m_player2))
        return false;

    // This checkpoint is immutable. Verify the expensive field-by-field
    // parity once; every candidate restores this same captured checkpoint.
    if (!m_restoreChecked) {
        m_restoreChecked = true;

        std::string mismatch;
        if (!matchesCheckpointState(playLayer->m_player1, m_player1, mismatch) &&
            !m_restoreMismatchLogged) {
            log::warn(
                "[Align] Native checkpoint P1 mismatch at progress {}: {} "
                "(expected {}, {}, rot {}, vy {}; got {}, {}, rot {}, vy {}). "
                "Keeping native restored state.",
                m_progress,
                mismatch,
                m_player1.pos.x, m_player1.pos.y,
                m_player1.rotation, m_player1.yVelocity,
                playLayer->m_player1->getPositionX(),
                playLayer->m_player1->getPositionY(),
                playLayer->m_player1->getRotation(),
                playLayer->m_player1->m_yVelocity
            );
            m_restoreMismatchLogged = true;
        }

        if (m_dual) {
            mismatch.clear();
            if (!matchesCheckpointState(playLayer->m_player2, m_player2, mismatch) &&
                !m_restoreMismatchLogged) {
                log::warn(
                    "[Align] Native checkpoint P2 mismatch at progress {}: {} "
                    "(expected {}, {}, rot {}, vy {}; got {}, {}, rot {}, vy {}). "
                    "Keeping native restored state.",
                    m_progress,
                    mismatch,
                    m_player2.pos.x, m_player2.pos.y,
                    m_player2.rotation, m_player2.yVelocity,
                    playLayer->m_player2->getPositionX(),
                    playLayer->m_player2->getPositionY(),
                    playLayer->m_player2->getRotation(),
                    playLayer->m_player2->m_yVelocity
                );
                m_restoreMismatchLogged = true;
            }
        }
    }

    log::debug("[Align] Snapshot restored through native checkpoint at progress {} (P1 {}, {})",
        m_progress,
        playLayer->m_player1->getPositionX(),
        playLayer->m_player1->getPositionY());

    return true;
}

void StateSnapshot::release() {
    m_checkpoint = nullptr;
}

} // namespace align
