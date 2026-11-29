#include "AlignmentSolver.hpp"
#include "GdrReader.hpp"
#include "SolverOverlay.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <fstream>
#include <limits>
#include <regex>
#include <sstream>
#include <unordered_map>

using namespace geode::prelude;

namespace align {

AlignmentSolver& AlignmentSolver::get() {
    static AlignmentSolver solver;
    return solver;
}

char const* actionName(ActionType action) {
    switch (action) {
        case ActionType::None: return "None";
        case ActionType::Press: return "Press";
        case ActionType::Release: return "Release";
        case ActionType::Swift: return "Swift";
        case ActionType::Unswift: return "Unswift";
        case ActionType::Double: return "Double";
        case ActionType::Replay: return "Replay";
    }
    return "Unknown";
}

static double wrapAngle(double angle) {
    angle = std::fmod(angle + 180.0, 360.0);
    if (angle < 0.0)
        angle += 360.0;
    return angle - 180.0;
}

bool Range::contains(double value) const {
    if (!enabled)
        return true;

    if (!std::isfinite(value) || !std::isfinite(lo) || !std::isfinite(hi))
        return false;

    if (std::abs(hi - lo) >= 360.0)
        return true;

    if (lo <= hi)
        return value >= lo && value <= hi;

    return value >= lo || value <= hi;
}

double Target::score(PlayerObject* player) const {
    if (!player)
        return std::numeric_limits<double>::infinity();

    double result = 0.0;

    auto add = [&](Range const& range, double value) {
        if (!range.enabled)
            return;

        double low = range.lo;
        double high = range.hi;

        if (low <= high) {
            if (value < low)
                result += std::log1p((low - value) / std::max(high - low, 1e-3));
            else if (value > high)
                result += std::log1p((value - high) / std::max(high - low, 1e-3));
        }
        else {
            if (!range.contains(value)) {
                double distanceToLow = std::abs(wrapAngle(value - low));
                double distanceToHigh = std::abs(wrapAngle(value - high));
                result += std::log1p(std::min(distanceToLow, distanceToHigh) /
                                     std::max(std::abs(wrapAngle(high - low)), 1e-3));
            }
        }
    };

    add(x, player->getPositionX());
    add(y, player->getPositionY());

    if (rotation.enabled) {
        double value = wrapAngle(player->getRotation());
        double low = wrapAngle(rotation.lo);
        double high = wrapAngle(rotation.hi);

        double rawWidth = rotation.hi - rotation.lo;
        double arcWidth = std::abs(wrapAngle(high - low));
        bool inside = low <= high
            ? value >= low && value <= high
            : value >= low || value <= high;

        if (std::abs(rawWidth) < 360.0 && !inside) {
            double distance = std::min(
                std::abs(wrapAngle(value - low)),
                std::abs(wrapAngle(value - high))
            );
            result += std::log1p(distance / std::max(arcWidth, 1e-3));
        }
    }

    add(yVelocity, player->m_yVelocity);

    return std::isfinite(result) ? result : std::numeric_limits<double>::infinity();
}

bool AlignmentSolver::plan(ActionType action, bool held,
                           std::vector<bool>& events,
                           bool& nextHeld, int& downCount) {
    events.clear();
    nextHeld = held;
    downCount = 0;

    switch (action) {
        case ActionType::None:
            return true;

        case ActionType::Press:
            if (held)
                return false;
            events = {true};
            nextHeld = true;
            downCount = 1;
            return true;

        case ActionType::Release:
            if (!held)
                return false;
            events = {false};
            nextHeld = false;
            return true;

        case ActionType::Swift:
            if (held)
                return false;
            events = {true, false};
            nextHeld = false;
            downCount = 1;
            return true;

        case ActionType::Unswift:
            if (!held)
                return false;
            events = {false, true};
            nextHeld = true;
            downCount = 1;
            return true;

        case ActionType::Double:
            if (held)
                events = {false, true, false, true};
            else
                events = {true, false, true, false};
            nextHeld = !held;
            downCount = 2;
            return true;
    }

    return false;
}

int AlignmentSolver::rel(PlayLayer* playLayer) const {
    if (!playLayer || !m_start.valid())
        return -1;

    return m_simulationFrame;
}

bool AlignmentSolver::step(PlayLayer* playLayer, std::vector<bool> const& events,
                           bool replayMacroButton) {
    if (!playLayer || m_config.tps <= 0)
        return false;

    m_stepping = true;

    struct SteppingGuard {
        bool& value;
        ~SteppingGuard() { value = false; }
    } guard{m_stepping};

    try {
        int relativeBefore = rel(playLayer);

        auto traceFrame = [](int frame) {
            switch (frame) {
                case 0: case 1: case 2:
                case 190: case 191: case 192:
                case 341: case 342: case 343:
                case 473: case 474: case 475:
                case 749: case 750: case 751:
                case 1001:
                    return true;
                default:
                    return false;
            }
        };

        auto logPlayerState = [&](char const* phase, int frame) {
            if (!m_traceFirstCandidate || !traceFrame(frame))
                return;

            PlayerObject* player = playLayer->m_player1;
            if (!player) {
                log::info("[Align][Trace] frame={} {} P1=null progress={}",
                    frame, phase, playLayer->m_gameState.m_currentProgress);
                return;
            }

            log::info(
                "[Align][Trace] frame={} {} progress={} x={:.6f} y={:.6f} "
                "rot={:.6f} vy={:.6f} speed={:.6f} gravity={:.6f} "
                "gravityMod={:.6f} ground={} upsideDown={} mode(ship={},bird={},"
                "ball={},dart={},robot={},spider={},swing={}) dual={}",
                frame, phase, playLayer->m_gameState.m_currentProgress,
                player->getPositionX(), player->getPositionY(),
                player->getRotation(), player->m_yVelocity,
                player->m_playerSpeed, player->m_gravity,
                player->m_gravityMod, player->m_isOnGround,
                player->m_isUpsideDown, player->m_isShip, player->m_isBird,
                player->m_isBall, player->m_isDart, player->m_isRobot,
                player->m_isSpider, player->m_isSwing,
                playLayer->m_gameState.m_isDualMode
            );
        };

        logPlayerState("before", relativeBefore);

        int queuedEvents = 0;

        if (relativeBefore >= 0 &&
            static_cast<size_t>(relativeBefore) < m_macroByFrame.size()) {
            bool outsideWindow =
                relativeBefore < m_config.windowStart ||
                relativeBefore > m_config.windowEnd;

            for (MacroInput const& macroInput :
                 m_macroByFrame[static_cast<size_t>(relativeBefore)]) {
                bool isSearchButton =
                    macroInput.button == 1 && !macroInput.player2;

                if (outsideWindow || !isSearchButton || replayMacroButton) {
                    playLayer->queueButton(
                        macroInput.button,
                        macroInput.down,
                        macroInput.player2,
                        0.0
                    );
                    ++queuedEvents;
                }
            }
        }

        for (bool down : events) {
            playLayer->queueButton(1, down, false, 0.0);
            ++queuedEvents;
        }

        m_status.lastStepQueuedEvents = queuedEvents;
        int before = static_cast<int>(playLayer->m_gameState.m_currentProgress);

        float dt = 1.0f / static_cast<float>(m_config.tps);
        playLayer->update(dt);

        logPlayerState("after", relativeBefore);

        int after = static_cast<int>(playLayer->m_gameState.m_currentProgress);

        m_status.lastProgressBefore = before;
        m_status.lastProgressAfter = after;
        m_status.progress = after;

        if (m_died)
            return false;

        ++m_simulationFrame;
        m_status.relativeProgress = m_simulationFrame;
        return true;
    }
    catch (...) {
        if (!m_died) {
            m_status.deathFrame = m_simulationFrame;
            m_status.deathProgress = playLayer
                ? static_cast<int>(playLayer->m_gameState.m_currentProgress)
                : m_status.progress;
            m_status.deathReason = "exception thrown during PlayLayer::update";
        }
        m_died = true;
        m_status.died = true;
        return false;
    }
}

bool AlignmentSolver::advanceTo(PlayLayer* playLayer, int relativeProgress,
                               bool replayMacroWindow) {
    static std::vector<bool> const noEvents;

    int limit = std::max(1, m_config.tps * 20);

    for (int i = 0; i < limit && rel(playLayer) < relativeProgress; ++i) {
        if (!step(playLayer, noEvents, replayMacroWindow))
            return false;
    }

    return rel(playLayer) >= relativeProgress;
}

bool AlignmentSolver::project(PlayLayer* playLayer, double& score) {
    if (!advanceTo(playLayer, m_config.evalFrame, true))
        return false;

    PlayerObject* player = playLayer->m_player1;

    if (m_target.usePlayer2 && playLayer->m_gameState.m_isDualMode)
        player = playLayer->m_player2;

    score = m_target.score(player);
    return std::isfinite(score);
}

bool AlignmentSolver::setStart(PlayLayer* playLayer) {
    if (!playLayer)
        return false;

    m_start = StateSnapshot::capture(playLayer);
    m_status = SolverStatus{};
    m_status.message = m_start.valid() ? "Start state captured" : "Start capture failed";
    m_status.progress = playLayer->m_gameState.m_currentProgress;
    m_simulationFrame = 0;
    m_status.relativeProgress = 0;

    log::info("[Align] Set start: progress={}, valid={}",
        playLayer->m_gameState.m_currentProgress, m_start.valid());

    return m_start.valid();
}

bool AlignmentSolver::begin(PlayLayer* playLayer,
                            SolverConfig const& config,
                            Target const& target) {
    m_status = SolverStatus{};

    if (!playLayer)
        return false;

    if (!m_start.valid()) {
        m_status.message = "Set a start state first";
        return false;
    }

    if (config.windowStart < 0 || config.windowEnd < config.windowStart ||
        config.evalFrame <= config.windowEnd || config.maxClicks < 0 ||
        config.tps <= 0 || config.beamWidth == 0 || config.maxNodes == 0 ||
        config.maxAttempts == 0) {
        m_status.message = "Invalid solver configuration";
        return false;
    }

    if (!target.x.enabled && !target.y.enabled &&
        !target.rotation.enabled && !target.yVelocity.enabled) {
        m_status.message = "Enable at least one target range";
        return false;
    }

    m_config = config;
    m_target = target;

    if (!std::isfinite(m_macroTps) || m_macroTps <= 0.0) {
        m_status.message = "Macro has an invalid TPS value";
        return false;
    }

    // Macro frame numbers are expressed at the recording TPS. Convert them
    // once into the simulation timeline before applying search-window frames.
    if (std::abs(m_macroTps - static_cast<double>(m_config.tps)) > 1e-6) {
        std::vector<int> convertedFrames;
        convertedFrames.reserve(m_macro.size());

        // Validate the entire conversion before mutating the stored macro.
        // A rejected configuration must not leave half the inputs rescaled.
        for (MacroInput const& input : m_macro) {
            long double converted = std::round(
                static_cast<long double>(input.frame) * m_config.tps / m_macroTps
            );
            if (!std::isfinite(static_cast<double>(converted)) ||
                converted < 0.0L ||
                converted > static_cast<long double>(std::numeric_limits<int>::max())) {
                m_status.message = "Macro frame exceeds the simulation timeline";
                return false;
            }
            convertedFrames.push_back(static_cast<int>(converted));
        }

        for (size_t i = 0; i < m_macro.size(); ++i)
            m_macro[i].frame = convertedFrames[i];

        log::info("[Align] Rescaled macro timeline: {:.3f} TPS -> {} TPS",
            m_macroTps, m_config.tps);
        m_macroTps = static_cast<double>(m_config.tps);
    }

    std::stable_sort(m_macro.begin(), m_macro.end(),
        [](MacroInput const& a, MacroInput const& b) {
            return a.frame < b.frame;
        });

    m_windowStartHeld = m_start.held();
    for (MacroInput const& input : m_macro) {
        if (input.frame < m_config.windowStart &&
            input.button == 1 && !input.player2)
            m_windowStartHeld = input.down;
    }

    if (m_config.randomSeed == 0)
        m_config.randomSeed = std::random_device{}();
    m_rng.seed(m_config.randomSeed);
    m_status.randomSeed = m_config.randomSeed;
    log::info("[Align] Random seed: {}", m_config.randomSeed);

    // GDR frames are relative to the recording timeline. Keep fixed macro
    // inputs after the search window in the replay, and evaluate only after
    // the final recorded input has been applied.
    int lastMacroFrame = -1;
    for (MacroInput const& input : m_macro)
        lastMacroFrame = std::max(lastMacroFrame, input.frame);

    static constexpr int maxMacroTimelineFrames = 1'000'000;
    if (lastMacroFrame >= maxMacroTimelineFrames) {
        m_status.message = "GDR timeline is too large to simulate safely";
        return false;
    }

    if (lastMacroFrame >= m_config.evalFrame) {
        int previousEvalFrame = m_config.evalFrame;
        m_config.evalFrame = lastMacroFrame + 1;
        log::info(
            "[Align] Extended evaluation frame {} -> {} to include all {} macro inputs",
            previousEvalFrame,
            m_config.evalFrame,
            m_macro.size()
        );
    }

    // step() runs once per simulated frame for every candidate. Index macro
    // events by frame once instead of scanning the entire macro on every step.
    m_macroByFrame.clear();
    m_macroByFrame.resize(static_cast<size_t>(m_config.evalFrame) + 1);
    for (MacroInput const& input : m_macro) {
        if (input.frame < 0 ||
            static_cast<size_t>(input.frame) >= m_macroByFrame.size())
            continue;
        m_macroByFrame[static_cast<size_t>(input.frame)].push_back(input);
    }

    m_solution.clear();
    m_pending.clear();
    m_playback.clear();
    m_beam.clear();
    m_next.clear();
    m_candidates.clear();
    m_evaluating = false;
    m_candidateActionIndex = 0;
    m_seenCandidates.clear();

    size_t branchCapacity = m_config.beamWidth;
    if (branchCapacity <= std::numeric_limits<size_t>::max() / 24)
        branchCapacity *= 24;
    else
        branchCapacity = m_config.maxNodes;
    branchCapacity = std::min(branchCapacity, m_config.maxNodes);

    m_candidates.reserve(branchCapacity);
    m_next.reserve(branchCapacity);
    m_seenCandidates.reserve(branchCapacity * 2);
    m_eventBuffer.clear();
    m_eventBuffer.reserve(8);

    m_beamIndex = 0;
    m_expandAttempt = 0;
    m_hasExpandingNode = false;
    m_expandingNode = Node{};
    m_nextGeneratedPair = 1;
    m_stagnantGenerations = 0;
    m_status.stagnantGenerations = 0;
    m_frame = 0;
    m_traceCaptured = false;
    m_traceFirstCandidate = false;
    m_status.bestScore = 1e18;
    m_status.generationBestScore = 1e18;
    m_simulationFrame = 0;
    m_preparing = true;
    m_tickLogged = false;
    m_autoPlay = false;
    m_frozen = true;
    SolverOverlay::setSearchActive(true);
    playLayer->setVisible(false);

    if (auto* scene = CCDirector::get()->getRunningScene()) {
        m_blackout = cocos2d::CCLayerColor::create({0, 0, 0, 255});
        if (m_blackout) {
            auto size = CCDirector::get()->getWinSize();
            m_blackout->setContentSize(size);
            m_blackout->setAnchorPoint({0.f, 0.f});
            m_blackout->setPosition({0.f, 0.f});
            // Keep the solver controls (added at z=10000) above the blackout.
            scene->addChild(m_blackout, 9999);
        }
    }
    m_status.running = true;
    m_status.frozen = true;
    m_status.preparing = true;
    m_status.message = "Preparing start state";
    m_status.currentFrame = 0;
    m_startedAt = std::chrono::steady_clock::now();

    // Restore inside tick(), not in the UI callback. This avoids loading
    // the same checkpoint twice before the first simulation update.
    log::info("[Align] Begin search: start={} end={} eval={}",
        config.windowStart, config.windowEnd, config.evalFrame);

    return true;
}

std::string AlignmentSolver::candidateKey(Node const& candidate) const {
    std::string key;
    key.reserve(sizeof(candidate.addedClicks) +
                candidate.actions.size() * (sizeof(int) * 2 + 2));

    key.append(reinterpret_cast<char const*>(&candidate.addedClicks),
               sizeof(candidate.addedClicks));

    // Pair IDs are allocation details. Canonicalize them by first appearance
    // while preserving which generated press/release events belong together.
    std::unordered_map<int, int> canonicalPairs;
    canonicalPairs.reserve(candidate.actions.size());

    int nextPair = 1;
    for (TimedAction const& action : candidate.actions) {
        key.append(reinterpret_cast<char const*>(&action.frame), sizeof(action.frame));
        key.push_back(static_cast<char>(action.type));
        key.push_back(action.generated ? '\x01' : '\x00');

        int pair = 0;
        if (action.generatedPair > 0) {
            auto [it, inserted] = canonicalPairs.emplace(
                action.generatedPair, nextPair
            );
            if (inserted)
                ++nextPair;
            pair = it->second;
        }

        key.append(reinterpret_cast<char const*>(&pair), sizeof(pair));
    }

    return key;
}

bool AlignmentSolver::validCandidate(Node const& candidate) const {
    bool held = m_windowStartHeld;

    std::unordered_map<int, int> pairPress;
    std::unordered_map<int, int> pairRelease;
    std::unordered_map<int, int> pairCount;

    for (TimedAction const& action : candidate.actions) {
        if (action.frame < m_config.windowStart ||
            action.frame > m_config.windowEnd)
            return false;

        if (action.type == ActionType::Press) {
            if (held)
                return false;
            held = true;
        }
        else if (action.type == ActionType::Release) {
            if (!held)
                return false;
            held = false;
        }
        else {
            return false;
        }

        if (action.generated) {
            if (action.generatedPair <= 0)
                return false;

            ++pairCount[action.generatedPair];
            if (action.type == ActionType::Press)
                pairPress[action.generatedPair] = action.frame;
            else
                pairRelease[action.generatedPair] = action.frame;
        }
        else if (action.generatedPair != 0) {
            return false;
        }
    }

    for (auto const& [pair, count] : pairCount) {
        auto press = pairPress.find(pair);
        auto release = pairRelease.find(pair);

        if (count != 2 ||
            press == pairPress.end() ||
            release == pairRelease.end() ||
            press->second >= release->second)
            return false;
    }

    return true;
}

bool AlignmentSolver::expand(
    PlayLayer* playLayer,
    Node const& node,
    int& attempt,
    std::chrono::steady_clock::time_point deadline
) {
    if (m_status.nodesGenerated >= m_config.maxNodes ||
        m_status.mutationsAttempted >= m_config.maxAttempts)
        return true;

    static constexpr int candidatesPerParent = 32;

    // Collect generated pairs once. Their shared ID lets us refine both
    // edges together without breaking the press/release relationship.
    std::vector<int> generatedPairs;
    std::unordered_set<int> seenPairs;
    generatedPairs.reserve(node.actions.size() / 2);
    seenPairs.reserve(node.actions.size());

    for (TimedAction const& action : node.actions) {
        if (!action.generated || action.generatedPair <= 0)
            continue;

        if (seenPairs.insert(action.generatedPair).second)
            generatedPairs.push_back(action.generatedPair);
    }

    // Find gaps where a complete press/release pair can be inserted without
    // changing the held state of any existing macro event.
    auto findAddSlots = [&](Node const& source) {
        std::vector<std::pair<size_t, std::pair<int, int>>> slots;
        bool held = m_windowStartHeld;
        int previousFrame = m_config.windowStart - 1;

        for (size_t i = 0; i <= source.actions.size(); ++i) {
            int nextFrame = i < source.actions.size()
                ? source.actions[i].frame
                : m_config.windowEnd + 1;
            int firstFrame = std::max(
                m_config.windowStart, previousFrame + 1
            );
            int lastFrame = std::min(
                m_config.windowEnd, nextFrame - 1
            );

            if (!held && lastFrame - firstFrame >= 1)
                slots.push_back({i, {firstFrame, lastFrame}});

            if (i < source.actions.size()) {
                TimedAction const& action = source.actions[i];
                held = action.type == ActionType::Press;
                previousFrame = action.frame;
            }
        }

        return slots;
    };

    auto addSlots = findAddSlots(node);
    bool canAddClick = node.addedClicks < m_config.maxClicks &&
                       !addSlots.empty();

    // Only select mutations that are possible for this parent. In particular,
    // don't spend 35% of attempts trying to shift/change/remove pairs when the
    // candidate does not contain any generated pairs yet.
    std::vector<int> operationKinds;
    std::vector<double> operationWeights;

    if (!node.actions.empty()) {
        operationKinds.push_back(0);
        operationWeights.push_back(45.0);
        operationKinds.push_back(3);
        operationWeights.push_back(10.0);
    }

    if (!generatedPairs.empty()) {
        operationKinds.push_back(1);
        operationWeights.push_back(20.0);
        operationKinds.push_back(2);
        operationWeights.push_back(15.0);
        operationKinds.push_back(5);
        operationWeights.push_back(3.0);
    }

    if (canAddClick) {
        operationKinds.push_back(4);
        operationWeights.push_back(7.0);
    }

    if (operationKinds.empty())
        return true;

    std::discrete_distribution<size_t> operationPick(
        operationWeights.begin(), operationWeights.end()
    );

    for (; attempt < candidatesPerParent; ++attempt) {
        if (m_status.nodesGenerated >= m_config.maxNodes ||
            m_status.mutationsAttempted >= m_config.maxAttempts)
            return true;
        if (std::chrono::steady_clock::now() >= deadline)
            return false;

        ++m_status.mutationsAttempted;

        Node candidate = node;
        bool changed = false;
        int operation = operationKinds[operationPick(m_rng)];

        // Sweep the immediate +/-1-frame neighborhood of the first few
        // actions before falling back to stochastic mutations.
        // Sweep both directions across the first ten events before random
        // mutations, so later GDR inputs are refined too.
        size_t coordinateAttempts = std::min<size_t>(
            20, node.actions.size() * 2
        );
        bool coordinateAttempt =
            static_cast<size_t>(attempt) < coordinateAttempts;
        if (coordinateAttempt)
            operation = 0;

        // 45%: refine one existing event by a small number of frames.
        // This is the main exploitation path for already-promising candidates.
        if (operation == 0 && !candidate.actions.empty()) {
            std::uniform_int_distribution<size_t> indexPick(
                0, candidate.actions.size() - 1
            );
            size_t index = coordinateAttempt
                ? static_cast<size_t>(attempt / 2)
                : indexPick(m_rng);

            int oldFrame = candidate.actions[index].frame;
            int mutationRadius = std::min(16, 3 + m_stagnantGenerations * 2);
            std::uniform_int_distribution<int> offsetPick(
                -mutationRadius, mutationRadius
            );
            int offset = coordinateAttempt
                ? ((attempt % 2) == 0 ? -1 : 1)
                : offsetPick(m_rng);
            if (offset == 0)
                offset = (m_rng() & 1u) ? 1 : -1;

            int lowerFrame = m_config.windowStart;
            int upperFrame = m_config.windowEnd;

            // Do not move an event across its current neighbors. That changes
            // the button-state sequence and wastes a mutation on invalid input.
            if (index > 0) {
                lowerFrame = std::max(
                    lowerFrame, candidate.actions[index - 1].frame + 1
                );
            }
            if (index + 1 < candidate.actions.size()) {
                upperFrame = std::min(
                    upperFrame, candidate.actions[index + 1].frame - 1
                );
            }

            TimedAction const& selectedAction = candidate.actions[index];
            if (selectedAction.generated && selectedAction.generatedPair > 0) {
                for (size_t i = 0; i < candidate.actions.size(); ++i) {
                    if (i == index ||
                        candidate.actions[i].generatedPair != selectedAction.generatedPair)
                        continue;

                    int pairedFrame = candidate.actions[i].frame;
                    if (selectedAction.type == ActionType::Press)
                        upperFrame = std::min(upperFrame, pairedFrame - 1);
                    else if (selectedAction.type == ActionType::Release)
                        lowerFrame = std::max(lowerFrame, pairedFrame + 1);
                }
            }

            if (lowerFrame > upperFrame) {
                ++m_status.mutationsRejected;
                continue;
            }

            int newFrame = std::clamp(
                oldFrame + offset,
                lowerFrame,
                upperFrame
            );

            if (newFrame == oldFrame) {
                if (oldFrame < upperFrame)
                    ++newFrame;
                else if (oldFrame > lowerFrame)
                    --newFrame;
            }

            if (newFrame != oldFrame) {
                candidate.actions[index].frame = newFrame;
                changed = true;
            }
        }
        // 20%: shift a generated press/release pair together. This explores
        // nearby timings while preserving the duration of the click.
        else if (operation == 1 && !generatedPairs.empty()) {
            std::uniform_int_distribution<size_t> pairPick(
                0, generatedPairs.size() - 1
            );
            int pair = generatedPairs[pairPick(m_rng)];

            size_t pressIndex = candidate.actions.size();
            size_t releaseIndex = candidate.actions.size();

            for (size_t i = 0; i < candidate.actions.size(); ++i) {
                TimedAction const& action = candidate.actions[i];
                if (action.generatedPair != pair)
                    continue;

                if (action.type == ActionType::Press)
                    pressIndex = i;
                else if (action.type == ActionType::Release)
                    releaseIndex = i;
            }

            if (pressIndex < candidate.actions.size() &&
                releaseIndex < candidate.actions.size()) {
                int pressFrame = candidate.actions[pressIndex].frame;
                int releaseFrame = candidate.actions[releaseIndex].frame;

                if (pressFrame >= releaseFrame) {
                    ++m_status.mutationsRejected;
                    continue;
                }

                int minShift = m_config.windowStart - pressFrame;
                int maxShift = m_config.windowEnd - releaseFrame;

                auto constrainPairShift = [&](size_t index) {
                    if (index > 0) {
                        minShift = std::max(
                            minShift,
                            candidate.actions[index - 1].frame + 1 -
                                candidate.actions[index].frame
                        );
                    }
                    if (index + 1 < candidate.actions.size()) {
                        maxShift = std::min(
                            maxShift,
                            candidate.actions[index + 1].frame - 1 -
                                candidate.actions[index].frame
                        );
                    }
                };
                constrainPairShift(pressIndex);
                constrainPairShift(releaseIndex);

                if (minShift <= maxShift && minShift != maxShift) {
                    int mutationRadius = std::min(16, 3 + m_stagnantGenerations * 2);
                    std::uniform_int_distribution<int> shiftPick(
                        -mutationRadius, mutationRadius
                    );
                    int shift = shiftPick(m_rng);
                    if (shift == 0)
                        shift = (m_rng() & 1u) ? 1 : -1;

                    shift = std::clamp(shift, minShift, maxShift);

                    if (shift != 0) {
                        candidate.actions[pressIndex].frame += shift;
                        candidate.actions[releaseIndex].frame += shift;
                        changed = true;
                    }
                }
            }
        }
        // 15%: change the duration of an existing generated click while
        // keeping its press strictly before its release.
        else if (operation == 2 && !generatedPairs.empty()) {
            std::uniform_int_distribution<size_t> pairPick(
                0, generatedPairs.size() - 1
            );
            int pair = generatedPairs[pairPick(m_rng)];

            size_t pressIndex = candidate.actions.size();
            size_t releaseIndex = candidate.actions.size();

            for (size_t i = 0; i < candidate.actions.size(); ++i) {
                TimedAction const& action = candidate.actions[i];
                if (action.generatedPair != pair)
                    continue;

                if (action.type == ActionType::Press)
                    pressIndex = i;
                else if (action.type == ActionType::Release)
                    releaseIndex = i;
            }

            if (pressIndex < candidate.actions.size() &&
                releaseIndex < candidate.actions.size()) {
                int pressFrame = candidate.actions[pressIndex].frame;
                int releaseFrame = candidate.actions[releaseIndex].frame;

                if (pressFrame >= releaseFrame) {
                    ++m_status.mutationsRejected;
                    continue;
                }

                int durationRadius = std::min(8, 2 + m_stagnantGenerations / 2);
                std::uniform_int_distribution<int> durationOffset(
                    -durationRadius, durationRadius
                );
                int offset = durationOffset(m_rng);
                if (offset == 0)
                    offset = (m_rng() & 1u) ? 1 : -1;

                if (m_rng() & 1u) {
                    int minPress = m_config.windowStart;
                    if (pressIndex > 0) {
                        minPress = std::max(
                            minPress, candidate.actions[pressIndex - 1].frame + 1
                        );
                    }
                    if (minPress < releaseFrame) {
                        int nextPress = std::clamp(
                            pressFrame + offset,
                            minPress,
                            releaseFrame - 1
                        );
                        changed = nextPress != pressFrame;
                        candidate.actions[pressIndex].frame = nextPress;
                    }
                }
                else {
                    int maxRelease = m_config.windowEnd;
                    if (releaseIndex + 1 < candidate.actions.size()) {
                        maxRelease = std::min(
                            maxRelease,
                            candidate.actions[releaseIndex + 1].frame - 1
                        );
                    }
                    if (maxRelease > pressFrame) {
                        int nextRelease = std::clamp(
                            releaseFrame + offset,
                            pressFrame + 1,
                            maxRelease
                        );
                        changed = nextRelease != releaseFrame;
                        candidate.actions[releaseIndex].frame = nextRelease;
                    }
                }
            }
        }
        // 10%: larger timing jump for escaping a local optimum.
        else if (operation == 3 && !candidate.actions.empty()) {
            std::uniform_int_distribution<size_t> indexPick(
                0, candidate.actions.size() - 1
            );
            size_t index = indexPick(m_rng);
            int oldFrame = candidate.actions[index].frame;
            int lowerFrame = m_config.windowStart;
            int upperFrame = m_config.windowEnd;

            // Do not move an event across its current neighbors. That changes
            // the button-state sequence and wastes a mutation on invalid input.
            if (index > 0) {
                lowerFrame = std::max(
                    lowerFrame, candidate.actions[index - 1].frame + 1
                );
            }
            if (index + 1 < candidate.actions.size()) {
                upperFrame = std::min(
                    upperFrame, candidate.actions[index + 1].frame - 1
                );
            }

            TimedAction const& selectedAction = candidate.actions[index];
            if (selectedAction.generated && selectedAction.generatedPair > 0) {
                for (size_t i = 0; i < candidate.actions.size(); ++i) {
                    if (i == index ||
                        candidate.actions[i].generatedPair != selectedAction.generatedPair)
                        continue;

                    int pairedFrame = candidate.actions[i].frame;
                    if (selectedAction.type == ActionType::Press)
                        upperFrame = std::min(upperFrame, pairedFrame - 1);
                    else if (selectedAction.type == ActionType::Release)
                        lowerFrame = std::max(lowerFrame, pairedFrame + 1);
                }
            }

            if (lowerFrame > upperFrame) {
                ++m_status.mutationsRejected;
                continue;
            }

            std::uniform_int_distribution<int> largeFramePick(
                lowerFrame, upperFrame
            );
            int newFrame = largeFramePick(m_rng);

            if (newFrame == oldFrame) {
                if (newFrame < upperFrame)
                    ++newFrame;
                else if (newFrame > lowerFrame)
                    --newFrame;
            }

            if (newFrame != oldFrame) {
                candidate.actions[index].frame = newFrame;
                changed = true;
            }
        }
        // Add a click pair only inside a gap where the button is currently
        // released. This keeps the new press/release adjacent in the logical
        // input sequence and avoids generating invalid held-state transitions.
        else if (operation == 4 && canAddClick) {
            std::uniform_int_distribution<size_t> slotPick(
                0, addSlots.size() - 1
            );
            auto const& slot = addSlots[slotPick(m_rng)];
            size_t insertIndex = slot.first;
            int firstFrame = slot.second.first;
            int lastFrame = slot.second.second;

            std::uniform_int_distribution<int> pressPick(
                firstFrame, lastFrame - 1
            );
            int pressFrame = pressPick(m_rng);

            std::uniform_int_distribution<int> releasePick(
                pressFrame + 1, lastFrame
            );
            int releaseFrame = releasePick(m_rng);

            int pair = m_nextGeneratedPair++;
            candidate.actions.insert(
                candidate.actions.begin() + static_cast<std::ptrdiff_t>(insertIndex),
                {pressFrame, ActionType::Press, true, pair}
            );
            candidate.actions.insert(
                candidate.actions.begin() + static_cast<std::ptrdiff_t>(insertIndex + 1),
                {releaseFrame, ActionType::Release, true, pair}
            );
            ++candidate.addedClicks;
            changed = true;
        }
        // Remove a generated pair so the search can simplify a candidate.
        else if (operation == 5 && !generatedPairs.empty() &&
                 candidate.addedClicks > 0) {
            std::uniform_int_distribution<size_t> pairPick(
                0, generatedPairs.size() - 1
            );
            int pair = generatedPairs[pairPick(m_rng)];

            candidate.actions.erase(
                std::remove_if(
                    candidate.actions.begin(),
                    candidate.actions.end(),
                    [pair](TimedAction const& action) {
                        return action.generatedPair == pair;
                    }
                ),
                candidate.actions.end()
            );

            --candidate.addedClicks;
            changed = true;
        }

        if (!changed) {
            ++m_status.mutationsRejected;
            continue;
        }

        std::stable_sort(candidate.actions.begin(), candidate.actions.end(),
            [](TimedAction const& a, TimedAction const& b) {
                return a.frame < b.frame;
            });

        // Reject impossible button-state transitions before simulating them.
        if (!validCandidate(candidate)) {
            ++m_status.mutationsRejected;
            continue;
        }

        std::string key = candidateKey(candidate);
        if (!m_seenCandidates.insert(key).second) {
            ++m_status.duplicateCandidates;
            ++m_status.mutationsRejected;
            continue;
        }

        ++m_status.iterations;
        ++m_status.nodesGenerated;
        ++m_status.mutationsAccepted;
        m_candidates.push_back(std::move(candidate));
    }

    return true;
}

void AlignmentSolver::tick(PlayLayer* playLayer, double budgetMilliseconds) {
    if (!m_status.running || !playLayer)
        return;

    if (!m_tickLogged) {
        log::info("[Align] Solver tick entered; preparing candidate replay");
        m_tickLogged = true;
    }

    auto start = std::chrono::steady_clock::now();
    auto deadline = start + std::chrono::duration_cast<
        std::chrono::steady_clock::duration
    >(std::chrono::duration<double, std::milli>(
        std::max(0.0, budgetMilliseconds)
    ));
    auto budgetExpired = [&]() {
        return std::chrono::steady_clock::now() >= deadline;
    };

    // Batch substantially more simulation frames per host update. The
    // wall-clock budget below still bounds the amount of work per update.
    static constexpr int maxSimulationStepsPerTick = 256;
    int simulationSteps = 0;

    if (m_preparing) {
        m_status.message = "Preparing original macro candidate";

        Node root;
        for (MacroInput const& input : m_macro) {
            if (input.button != 1 || input.player2 ||
                input.frame < m_config.windowStart ||
                input.frame > m_config.windowEnd)
                continue;

            root.actions.push_back({
                input.frame,
                input.down ? ActionType::Press : ActionType::Release
            });
        }

        std::stable_sort(root.actions.begin(), root.actions.end(),
            [](TimedAction const& a, TimedAction const& b) {
                return a.frame < b.frame;
            });

        if (!validCandidate(root)) {
            log::warn(
                "[Align] Root macro candidate rejected: invalid press/release sequence "
                "({} search-button events in frames {}..{})",
                root.actions.size(), m_config.windowStart, m_config.windowEnd
            );
            finish(playLayer, false, "Macro has an invalid press/release sequence");
            return;
        }

        m_seenCandidates.insert(candidateKey(root));
        ++m_status.nodesGenerated;
        ++m_status.iterations;
        m_candidates.push_back(std::move(root));

        log::info(
            "[Align] Queued root candidate: actions={}, evalFrame={}, TPS={}, "
            "maxClicks={}, beamWidth={}, maxNodes={}",
            m_candidates.back().actions.size(), m_config.evalFrame, m_config.tps,
            m_config.maxClicks, m_config.beamWidth, m_config.maxNodes
        );

        m_preparing = false;
        m_status.preparing = false;
        m_status.message = "Evaluating candidates";
    }

    while (m_status.running && !budgetExpired()) {
        if (!m_evaluating) {
            if (!m_candidates.empty()) {
                m_candidate = std::move(m_candidates.back());
                m_candidates.pop_back();

                if (!m_start.restore(playLayer)) {
                    finish(playLayer, false, "Could not restore start checkpoint");
                    break;
                }

                m_simulationFrame = 0;
                m_candidateActionIndex = 0;
                m_died = false;
                m_traceFirstCandidate = !m_traceCaptured;
                m_traceCaptured = true;

                if (m_traceFirstCandidate) {
                    PlayerObject* player = playLayer->m_player1;
                    if (player) {
                        log::info(
                            "[Align][Trace] restored-start progress={} x={:.6f} "
                            "y={:.6f} rot={:.6f} vy={:.6f} speed={:.6f} "
                            "gravity={:.6f} gravityMod={:.6f} ground={} "
                            "dual={} simFrame={}",
                            playLayer->m_gameState.m_currentProgress,
                            player->getPositionX(), player->getPositionY(),
                            player->getRotation(), player->m_yVelocity,
                            player->m_playerSpeed, player->m_gravity,
                            player->m_gravityMod, player->m_isOnGround,
                            playLayer->m_gameState.m_isDualMode,
                            m_simulationFrame
                        );
                    }
                    log::info(
                        "[Align][Trace] first candidate actions={} evalFrame={} "
                        "window={}..{} tps={}",
                        m_candidate.actions.size(), m_config.evalFrame,
                        m_config.windowStart, m_config.windowEnd, m_config.tps
                    );
                }

                m_evaluating = true;
                m_status.message = "Simulating candidate";
            }
            else if (m_hasExpandingNode || m_beamIndex < m_beam.size()) {
                if (!m_hasExpandingNode) {
                    m_expandingNode = m_beam[m_beamIndex++];
                    m_expandAttempt = 0;
                    m_hasExpandingNode = true;
                }

                if (expand(playLayer, m_expandingNode, m_expandAttempt, deadline)) {
                    m_hasExpandingNode = false;
                    m_expandAttempt = 0;
                }
                else {
                    break;
                }
                continue;
            }
            else if (!m_next.empty()) {
                std::sort(m_next.begin(), m_next.end(),
                    [](Node const& a, Node const& b) {
                        return a.score < b.score;
                    });

                std::vector<Node> selected;
                selected.reserve(m_config.beamWidth);
                std::vector<bool> chosen(m_next.size(), false);

                // Elitism: keep the strongest parents alive across generations.
                // Without this, a good candidate can vanish just because all
                // of its newly generated children score worse.
                std::unordered_set<std::string> selectedKeys;
                selectedKeys.reserve(m_config.beamWidth * 2);

                // Diversity only rejects candidates with the same action count
                // and action-type sequence. Index those shapes so unrelated
                // candidates skip the full timing-distance comparison.
                auto actionShape = [](Node const& node) {
                    uint64_t hash = 1469598103934665603ull;
                    hash ^= static_cast<uint64_t>(node.actions.size());
                    hash *= 1099511628211ull;

                    for (TimedAction const& action : node.actions) {
                        hash ^= static_cast<uint8_t>(action.type);
                        hash *= 1099511628211ull;
                    }

                    return hash;
                };

                std::unordered_map<uint64_t, std::vector<size_t>> selectedByShape;
                selectedByShape.reserve(m_config.beamWidth);

                auto rememberSelectedShape = [&](size_t index) {
                    selectedByShape[actionShape(selected[index])].push_back(index);
                };

                size_t eliteCount = std::min(
                    m_beam.size(),
                    std::max<size_t>(1, m_config.beamWidth / 8)
                );

                for (size_t i = 0; i < eliteCount &&
                     selected.size() < m_config.beamWidth; ++i) {
                    std::string key = candidateKey(m_beam[i]);
                    if (!selectedKeys.insert(key).second)
                        continue;

                    selected.push_back(m_beam[i]);
                    rememberSelectedShape(selected.size() - 1);
                }

                auto sufficientlyDifferent = [&](Node const& candidate) {
                    // Preserve physically distinct outcomes, not just distinct
                    // input sequences. Normalize by each target interval width.
                    if (candidate.stateValid) {
                        for (Node const& kept : selected) {
                            if (!kept.stateValid)
                                continue;

                            auto normalizedDelta = [](double a, double b,
                                                      Range const& range,
                                                      bool angular = false) {
                                double delta = angular
                                    ? std::abs(wrapAngle(a - b))
                                    : std::abs(a - b);
                                double scale = range.enabled
                                    ? (angular
                                        ? std::abs(wrapAngle(range.hi - range.lo))
                                        : std::abs(range.hi - range.lo))
                                    : 1.0;
                                return delta / std::max(scale, 1e-3);
                            };

                            double stateDistance =
                                normalizedDelta(candidate.x, kept.x, m_target.x) +
                                normalizedDelta(candidate.y, kept.y, m_target.y) +
                                normalizedDelta(candidate.rotation, kept.rotation,
                                                m_target.rotation, true) +
                                normalizedDelta(candidate.yVelocity, kept.yVelocity,
                                                m_target.yVelocity);

                            if (stateDistance < 1.0)
                                return false;
                        }
                    }

                    auto found = selectedByShape.find(actionShape(candidate));
                    if (found == selectedByShape.end())
                        return true;

                    for (size_t index : found->second) {
                        Node const& kept = selected[index];

                        if (candidate.actions.size() != kept.actions.size())
                            continue;

                        bool sameShape = true;
                        for (size_t i = 0; i < candidate.actions.size(); ++i) {
                            if (candidate.actions[i].type != kept.actions[i].type) {
                                sameShape = false;
                                break;
                            }
                        }

                        if (!sameShape)
                            continue;

                        double distance = 0.0;
                        for (size_t i = 0; i < candidate.actions.size(); ++i) {
                            distance += std::min(
                                std::abs(candidate.actions[i].frame -
                                         kept.actions[i].frame) / 4.0,
                                1.0
                            );
                        }

                        if (distance < 1.0)
                            return false;
                    }

                    return true;
                };

                // First pass favors score while enforcing input-sequence diversity.
                for (size_t i = 0; i < m_next.size() &&
                     selected.size() < m_config.beamWidth; ++i) {
                    if (sufficientlyDifferent(m_next[i])) {
                        std::string key = candidateKey(m_next[i]);
                        if (!selectedKeys.insert(key).second) {
                            chosen[i] = true;
                            continue;
                        }

                        selected.push_back(std::move(m_next[i]));
                        rememberSelectedShape(selected.size() - 1);
                        chosen[i] = true;
                    }
                }

                // If the diversity threshold was too strict, fill remaining
                // beam slots with the next-best candidates.
                for (size_t i = 0; i < m_next.size() &&
                     selected.size() < m_config.beamWidth; ++i) {
                    if (!chosen[i]) {
                        std::string key = candidateKey(m_next[i]);
                        if (!selectedKeys.insert(key).second)
                            continue;

                        selected.push_back(std::move(m_next[i]));
                        rememberSelectedShape(selected.size() - 1);
                    }
                }

                std::sort(selected.begin(), selected.end(),
                    [](Node const& a, Node const& b) {
                        return a.score < b.score;
                    });

                if (m_status.bestGeneration == m_frame)
                    m_stagnantGenerations = 0;
                else
                    ++m_stagnantGenerations;
                m_status.stagnantGenerations = m_stagnantGenerations;

                log::info(
                    "[Align] Generation {} complete: generationBest={}, globalBest={}, "
                    "beam={}, elites={}, nodesGenerated={}, attempted={}, accepted={}, "
                    "rejected={}, duplicates={}",
                    m_frame,
                    m_status.generationBestScore,
                    m_status.bestScore,
                    selected.size(),
                    eliteCount,
                    m_status.nodesGenerated,
                    m_status.mutationsAttempted,
                    m_status.mutationsAccepted,
                    m_status.mutationsRejected,
                    m_status.duplicateCandidates
                );

                m_beam = std::move(selected);
                m_next.clear();
                m_beamIndex = 0;
                ++m_frame;
                m_status.generationBestScore = 1e18;

                if (m_status.nodesGenerated >= m_config.maxNodes) {
                    finish(playLayer, false, "Search node limit reached");
                    break;
                }

                m_status.message =
                    "Mutating macro inputs, generation " + std::to_string(m_frame);
                continue;
            }
            else if (!m_beam.empty() &&
                     m_status.mutationsAttempted < m_config.maxAttempts &&
                     m_status.nodesGenerated < m_config.maxNodes) {
                // A mutation pass can legitimately produce no valid child.
                // Keep the best beam and run another stochastic pass rather
                // than terminating hundreds of attempts before the budget.
                ++m_frame;
                m_beamIndex = 0;
                m_status.generationBestScore = 1e18;
                m_status.message = "Retrying mutation pass, generation " +
                    std::to_string(m_frame);
                log::warn(
                    "[Align] Generation produced no children; retrying retained beam "
                    "(generation={}, attempts={}/{}, beam={}, bestScore={})",
                    m_frame, m_status.mutationsAttempted, m_config.maxAttempts,
                    m_beam.size(), m_status.bestScore
                );
                continue;
            }
            else {
                std::string reason =
                    m_status.mutationsAttempted >= m_config.maxAttempts
                        ? "Mutation attempt limit reached"
                        : m_status.nodesGenerated >= m_config.maxNodes
                            ? "Search node limit reached"
                            : "No valid new candidates remain";
                log::warn(
                    "[Align] Search terminated: reason={}, generation={}, "
                    "attemptedMutations={}/{}, acceptedMutations={}, generatedNodes={}, "
                    "survivingBranches={}, beam={}, bestScore={}",
                    reason, m_frame, m_status.mutationsAttempted,
                    m_config.maxAttempts, m_status.mutationsAccepted,
                    m_status.nodesGenerated, m_status.survivingBranches,
                    m_beam.size(), m_status.bestScore
                );
                finish(playLayer, false, reason);
                break;
            }
        }

        if (!m_evaluating)
            continue;

        if (m_simulationFrame < m_config.evalFrame) {
            int frame = m_simulationFrame;
            m_eventBuffer.clear();

            while (m_candidateActionIndex < m_candidate.actions.size() &&
                   m_candidate.actions[m_candidateActionIndex].frame == frame) {
                TimedAction const& action =
                    m_candidate.actions[m_candidateActionIndex];

                if (action.type != ActionType::Press &&
                    action.type != ActionType::Release) {
                    m_evaluating = false;
                    log::debug("[Align] Candidate rejected: unsupported action");
                    break;
                }

                m_eventBuffer.push_back(action.type == ActionType::Press);
                ++m_candidateActionIndex;
            }

            if (!m_evaluating)
                continue;

            if (!step(playLayer, m_eventBuffer, false)) {
                m_evaluating = false;
                m_traceFirstCandidate = false;
                m_status.died = m_died;
                ++m_status.mutationsRejected;
                log::debug("[Align] Candidate replay failed at frame {}",
                    m_simulationFrame);
                continue;
            }

            ++simulationSteps;
            if (simulationSteps >= maxSimulationStepsPerTick)
                break;
        }

        if (m_evaluating && m_simulationFrame >= m_config.evalFrame) {
            PlayerObject* player = playLayer->m_player1;
            if (m_target.usePlayer2 && playLayer->m_gameState.m_isDualMode)
                player = playLayer->m_player2;

            m_candidate.score = m_target.score(player);
            m_evaluating = false;
            m_traceFirstCandidate = false;

            if (m_status.survivingBranches == 0) {
                log::info(
                    "[Align][Trace] first candidate final score={} x={:.6f} "
                    "y={:.6f} rot={:.6f} vy={:.6f} progress={} simFrame={}",
                    m_candidate.score,
                    player ? player->getPositionX() : 0.0,
                    player ? player->getPositionY() : 0.0,
                    player ? player->getRotation() : 0.0,
                    player ? player->m_yVelocity : 0.0,
                    playLayer->m_gameState.m_currentProgress,
                    m_simulationFrame
                );
            }

            if (!std::isfinite(m_candidate.score)) {
                ++m_status.mutationsRejected;
                log::debug("[Align] Candidate rejected: non-finite score");
                continue;
            }

            ++m_status.survivingBranches;
            m_status.generationBestScore = std::min(
                m_status.generationBestScore, m_candidate.score
            );

            m_candidate.stateValid = player != nullptr;
            if (player) {
                m_candidate.x = player->getPositionX();
                m_candidate.y = player->getPositionY();
                m_candidate.rotation = player->getRotation();
                m_candidate.yVelocity = player->m_yVelocity;
            }

            if (m_candidate.score < m_status.bestScore) {
                m_status.bestScore = m_candidate.score;
                m_status.bestGeneration = m_frame;
                m_status.bestPositionValid = player != nullptr;

                if (player) {
                    m_status.bestX = player->getPositionX();
                    m_status.bestY = player->getPositionY();
                    m_status.bestRotation = player->getRotation();
                    m_status.bestYVelocity = player->m_yVelocity;
                }

                std::ostringstream bestActions;
                for (TimedAction const& action : m_candidate.actions) {
                    bestActions << action.frame << ':'
                                << actionName(action.type)
                                << (action.generated ? "*" : "")
                                << ' ';
                }
                m_status.bestCandidateActions = bestActions.str();
                ++m_status.scoreImprovements;

                log::info(
                    "[Align] New best: score={} targetMatch={} X={} Y={} rotation={} "
                    "YVelocity={} generation={} actions={}",
                    m_status.bestScore,
                    m_status.bestScore == 0.0,
                    m_status.bestX,
                    m_status.bestY,
                    m_status.bestRotation,
                    m_status.bestYVelocity,
                    m_status.bestGeneration,
                    m_status.bestCandidateActions
                );
            }

            if (m_candidate.score <= 0.0) {
                m_pending = m_candidate.actions;
                finish(playLayer, true, "Solution found");
                break;
            }

            m_next.push_back(std::move(m_candidate));
        }

        if (simulationSteps >= maxSimulationStepsPerTick)
            break;
    }

    // Refresh status even when the per-tick simulation-step cap is reached.
    m_status.beamSize = static_cast<int>(m_beam.size());
    m_status.nextSize = static_cast<int>(m_next.size());
    m_status.beamIndex = static_cast<int>(m_beamIndex);
    m_status.currentFrame = m_frame;
    m_status.progress = playLayer->m_gameState.m_currentProgress;
    m_status.relativeProgress = m_simulationFrame;
    m_status.elapsedSeconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - m_startedAt
    ).count();
}


void AlignmentSolver::finish(PlayLayer* playLayer, bool solved, std::string message) {
    log::info(
        "[Align] Search finished: solved={}, reason={}, attempts={}/{}, "
        "accepted={}, rejected={}, generated={}, evaluated={}, bestScore={}, generation={}",
        solved, message, m_status.mutationsAttempted, m_config.maxAttempts,
        m_status.mutationsAccepted, m_status.mutationsRejected,
        m_status.nodesGenerated, m_status.survivingBranches, m_status.bestScore, m_frame
    );
    m_status.running = false;
    m_status.solved = solved;
    m_status.preparing = false;
    m_status.message = std::move(message);
    SolverOverlay::setSearchActive(false);

    if (solved) {
        m_solution = m_pending;
        buildPlayback();
    }

    m_beam.clear();
    m_next.clear();
    m_candidates.clear();
    m_evaluating = false;
    m_candidateActionIndex = 0;
    m_beamIndex = 0;
    m_expandAttempt = 0;
    m_hasExpandingNode = false;
    m_expandingNode = Node{};

    if (playLayer && m_start.valid()) {
        m_start.restore(playLayer);
        m_simulationFrame = 0;
    }

    if (playLayer)
        playLayer->setVisible(true);

    if (m_blackout) {
        m_blackout->removeFromParentAndCleanup(true);
        m_blackout = nullptr;
    }

    m_preparing = false;

    // A failed or manually stopped search must release the gameplay freeze.
    // A solved search stays frozen until the user explicitly presses Play.
    if (!solved) {
        m_frozen = false;
        m_status.frozen = false;
    }
}

void AlignmentSolver::stop(PlayLayer* playLayer, std::string message) {
    if (m_status.running)
        finish(playLayer, false, std::move(message));
    else {
        m_frozen = false;
        m_status.frozen = false;
        if (playLayer)
            playLayer->setVisible(true);
    }
}

void AlignmentSolver::buildPlayback() {
    m_playback.clear();

    for (TimedAction const& action : m_solution) {
        if (action.type != ActionType::Press &&
            action.type != ActionType::Release)
            continue;

        m_playback[action.frame].push_back(
            action.type == ActionType::Press
        );
    }
}

void AlignmentSolver::startAutoPlay(PlayLayer* playLayer) {
    if (!m_status.solved || !playLayer || !m_start.valid())
        return;

    if (!m_start.restore(playLayer))
        return;

    m_simulationFrame = 0;
    m_lastAutoProgress = -1;
    m_autoPlay = true;
    m_frozen = false;
    m_status.frozen = false;
}

void AlignmentSolver::autoPlayInject(PlayLayer* playLayer) {
    if (!m_autoPlay || m_stepping || !playLayer)
        return;

    int relative = rel(playLayer);

    if (relative < 0)
        return;

    if (relative > m_config.evalFrame) {
        m_autoPlay = false;
        return;
    }

    if (relative == m_lastAutoProgress)
        return;

    m_lastAutoProgress = relative;

    auto found = m_playback.find(relative);

    for (MacroInput const& input : m_macro) {
        bool isSearchButton =
            input.button == 1 && !input.player2;
        bool outsideWindow =
            relative < m_config.windowStart ||
            relative > m_config.windowEnd;

        if (input.frame == relative && (outsideWindow || !isSearchButton)) {
            playLayer->queueButton(
                input.button, input.down, input.player2, 0.0
            );
        }
    }

    if (found != m_playback.end()) {
        for (bool down : found->second)
            playLayer->queueButton(1, down, false, 0.0);
    }
}

void AlignmentSolver::onGameUpdate() {
    if (m_autoPlay && !m_stepping)
        ++m_simulationFrame;
}

void AlignmentSolver::clear() {
    SolverOverlay::setSearchActive(false);
    m_autoPlay = false;
    m_preparing = false;
    m_tickLogged = false;
    m_stepping = false;
    m_simulationFrame = 0;
    m_frozen = false;
    m_died = true;

    m_start.release();
    if (m_blackout) {
        m_blackout->removeFromParentAndCleanup(true);
        m_blackout = nullptr;
    }
    if (auto* playLayer = PlayLayer::get())
        playLayer->setVisible(true);

    m_beam.clear();
    m_next.clear();
    m_candidates.clear();
    m_evaluating = false;
    m_candidateActionIndex = 0;
    m_pending.clear();
    m_solution.clear();
    m_playback.clear();
    m_seenCandidates.clear();
    m_stagnantGenerations = 0;
    m_status = SolverStatus{};
}

std::string AlignmentSolver::describe() const {
    if (m_solution.empty())
        return m_status.solved ? "Solved with no inputs (coast)" : "";

    std::ostringstream output;
    for (TimedAction const& action : m_solution) {
        output << "Frame " << action.frame
               << ": " << actionName(action.type) << "\n";
    }
    return output.str();
}

std::string AlignmentSolver::macroText() const {
    std::ostringstream output;
    std::vector<MacroInput> timeline;
    timeline.reserve(m_macro.size() + m_solution.size());

    for (MacroInput const& input : m_macro) {
        bool isSearchButton = input.button == 1 && !input.player2;
        bool outsideWindow = input.frame < m_config.windowStart ||
                             input.frame > m_config.windowEnd;
        if (outsideWindow || !isSearchButton)
            timeline.push_back(input);
    }

    for (auto const& [frame, events] : m_playback) {
        for (bool down : events)
            timeline.push_back({frame, 1, down, false});
    }

    std::stable_sort(timeline.begin(), timeline.end(),
        [](MacroInput const& a, MacroInput const& b) {
            return a.frame < b.frame;
        });

    output << "# Alignment Solver | relative frames | tps " << m_config.tps << "\n";
    for (MacroInput const& input : timeline) {
        output << input.frame << " " << input.button << " "
               << (input.down ? "down" : "up") << " "
               << (input.player2 ? "p2" : "p1") << "\n";
    }

    return output.str();
}

bool AlignmentSolver::loadMacroText(std::string const& text) {
    m_macro.clear();
    m_macroTps = 240.0;

    std::istringstream input(text);
    std::string line;

    while (std::getline(input, line)) {
        if (line.empty() || line[0] == '#')
            continue;

        for (char& c : line)
            if (c == ',' || c == ';' || c == '\t') c = ' ';

        std::istringstream tokens(line);
        int frame = 0;
        int button = 1;
        std::string first;

        if (!(tokens >> frame >> first))
            continue;

        std::string action;
        std::string player;
        bool down = false;
        bool player2 = false;
        bool parsed = false;

        if (first.find_first_not_of("0123456789") == std::string::npos) {
            button = std::stoi(first);
            if (!(tokens >> action))
                continue;
        }
        else {
            action = first;
        }

        std::transform(action.begin(), action.end(), action.begin(),
            [](unsigned char c) { return (char)std::tolower(c); });

        if (action == "down" || action == "press" || action == "1" || action == "true" || action == "p") {
            down = true;
            parsed = true;
        }
        else if (action == "up" || action == "release" || action == "0" || action == "false" || action == "r") {
            down = false;
            parsed = true;
        }

        if (tokens >> player) {
            std::transform(player.begin(), player.end(), player.begin(),
                [](unsigned char c) { return (char)std::tolower(c); });
            player2 = player == "p2" || player == "2" || player == "true";
        }

        if (parsed && frame >= 0 && button >= 1)
            m_macro.push_back({frame, button, down, player2});
    }

    if (!m_macro.empty()) {
        std::sort(m_macro.begin(), m_macro.end(),
            [](MacroInput const& a, MacroInput const& b) {
                return a.frame < b.frame;
            });
        log::info("[Align] Parsed text macro inputs: {}", m_macro.size());
        return true;
    }

    static std::regex frameObject(
        "\\\"frame\\\"\\s*:\\s*(\\d+)"
        "[^{}]*?"
        "\\\"(?:button|p)\\\"\\s*:\\s*(\\d+)"
        "[^{}]*?"
        "\\\"(?:down|isDown|pressed)\\\"\\s*:\\s*(true|false|1|0)",
        std::regex::icase
    );

    std::smatch match;
    std::string remaining = text;

    while (std::regex_search(remaining, match, frameObject)) {
        int frame = std::stoi(match[1]);
        int button = std::stoi(match[2]);
        std::string value = match[3];
        std::transform(value.begin(), value.end(), value.begin(),
            [](unsigned char c) { return (char)std::tolower(c); });

        m_macro.push_back({frame, button,
            value == "true" || value == "1", false});

        remaining = match.suffix().str();
    }

    if (!m_macro.empty()) {
        std::sort(m_macro.begin(), m_macro.end(),
            [](MacroInput const& a, MacroInput const& b) {
                return a.frame < b.frame;
            });
        log::info("[Align] Parsed JSON macro inputs: {}", m_macro.size());
        return true;
    }

    m_status.message = "No supported text macro inputs found";
    return false;
}

bool AlignmentSolver::loadMacro(std::filesystem::path const& path) {
    m_macro.clear();
    m_macroTps = 240.0;
    m_macroPath = path;

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        m_status.message = "Could not open macro file: " + path.filename().string();
        return false;
    }

    std::string content(
        (std::istreambuf_iterator<char>(file)),
        std::istreambuf_iterator<char>()
    );

    if (content.size() >= 4 && content.compare(0, 4, "ECH2", 4) == 0) {
        m_macro.clear();
        m_status.message = "Echo replay loaded (0 extractable inputs)";
        log::info("[Align] Echo replay recognized: {}", path.filename().string());
        return true;
    }

    std::string extension = path.extension().string();
    std::string filename = path.filename().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(filename.begin(), filename.end(), filename.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    auto first = std::find_if(content.begin(), content.end(),
        [](unsigned char c) { return !std::isspace(c); });
    bool isGdrJson = filename.size() >= 9 &&
        filename.compare(filename.size() - 9, 9, ".gdr.json") == 0;
    bool isGdr = extension == ".gdr" || extension == ".gdr2" ||
        isGdrJson ||
        (content.size() >= 3 && content.compare(0, 3, "GDR", 3) == 0) ||
        (extension == ".json" && first != content.end() && *first == '{' &&
         content.find(R"("inputs")") != std::string::npos);

    if (isGdr) {
        GdrReplay replay;
        std::string error;

        if (!readGdrFile(path.string(), replay, error)) {
            m_status.message = "GDR import failed: " + error;
            log::warn("[Align] GDR import failed: {}", error);
            return false;
        }

        m_macro.reserve(replay.inputs.size());

        for (GdrInput const& input : replay.inputs) {
            m_macro.push_back({
                static_cast<int>(input.frame),
                std::max<int>(1, input.button),
                input.down,
                input.player2
            });
        }

        m_status.message = "GDR macro loaded (" +
            std::to_string(m_macro.size()) + " inputs)";

        if (!std::isfinite(replay.framerate) || replay.framerate <= 0.0) {
            m_macro.clear();
            m_status.message = "GDR import failed: invalid macro TPS";
            log::warn("[Align] GDR import rejected: invalid TPS {}", replay.framerate);
            return false;
        }
        m_macroTps = replay.framerate;

        log::info("[Align] Loaded GDR macro: {} inputs, {:.1f} TPS",
            m_macro.size(), m_macroTps);

        return true;
    }

    if (!loadMacroText(content)) {
        m_status.message = "Unsupported replay format: " + path.filename().string();
        return false;
    }

    return true;
}

} // namespace align
