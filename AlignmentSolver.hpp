#pragma once

#include <Geode/Geode.hpp>
#include "StateSnapshot.hpp"
#include <chrono>
#include <filesystem>
#include <map>
#include <random>
#include <unordered_set>
#include <string>
#include <vector>

namespace align {

struct Range {
    bool enabled = false;
    double lo = 0.0;
    double hi = 0.0;

    bool contains(double value) const;
};

struct Target {
    Range x;
    Range y;
    Range rotation;
    Range yVelocity;
    bool usePlayer2 = false;

    double score(PlayerObject* player) const;
};

enum class ActionType : uint8_t {
    None,
    Press,
    Release,
    Swift,
    Unswift,
    Double,
    Replay
};

char const* actionName(ActionType action);

struct TimedAction {
    int frame = 0;
    ActionType type = ActionType::None;
    bool generated = false;
    int generatedPair = 0;
};

struct MacroInput {
    int frame = 0;
    int button = 1;
    bool down = false;
    bool player2 = false;
};

struct SolverConfig {
    int windowStart = 0;
    int windowEnd = 30;
    int evalFrame = 31;
    int maxClicks = 2;
    int tps = 240;
    size_t beamWidth = 64;
    size_t maxNodes = 20000;
    size_t maxAttempts = 1000;
    bool allowSwift = true;
    bool allowUnswift = true;
    bool allowDouble = false;
    bool exhaustive = false;
    uint32_t randomSeed = 0;
};

struct SolverStatus {
    bool running = false;
    bool solved = false;
    bool frozen = false;
    bool stepping = false;
    bool preparing = false;
    bool died = false;
    uint64_t iterations = 0;
    uint64_t nodesGenerated = 0;
    uint64_t survivingBranches = 0;
    uint64_t duplicateCandidates = 0;
    uint64_t mutationsAttempted = 0;
    uint64_t mutationsAccepted = 0;
    uint64_t mutationsRejected = 0;
    uint64_t scoreImprovements = 0;
    uint32_t randomSeed = 0;
    int stagnantGenerations = 0;
    double bestScore = 1e18;
    double generationBestScore = 1e18;
    double bestX = 0.0;
    double bestY = 0.0;
    double bestRotation = 0.0;
    double bestYVelocity = 0.0;
    bool bestPositionValid = false;
    int bestGeneration = 0;
    std::string bestCandidateActions;
    double elapsedSeconds = 0.0;
    int currentFrame = 0;
    int progress = -1;
    int relativeProgress = -1;
    int beamSize = 0;
    int nextSize = 0;
    int beamIndex = 0;
    int lastProgressBefore = -1;
    int lastProgressAfter = -1;
    int lastStepQueuedEvents = 0;
    int deathFrame = -1;
    int deathProgress = -1;
    std::string deathReason;
    std::string message;
};

class AlignmentSolver {
public:
    static AlignmentSolver& get();

    bool setStart(PlayLayer* playLayer);
    bool loadMacro(std::filesystem::path const& path);
    bool loadMacroText(std::string const& text);
    bool hasMacro() const { return !m_macro.empty(); }
    size_t macroInputCount() const { return m_macro.size(); }
    bool begin(PlayLayer* playLayer, SolverConfig const& config, Target const& target);
    void stop(PlayLayer* playLayer, std::string message = "Stopped");
    void tick(PlayLayer* playLayer, double budgetMilliseconds);
    void clear();

    void setFrozen(bool frozen) { m_frozen = frozen; }
    bool frozen() const { return m_frozen; }
    bool isStepping() const { return m_stepping; }
    bool hasStart() const { return m_start.valid(); }
    void markDead(char const* reason = "unknown", int gameProgress = -1) {
        if (!m_died) {
            m_status.deathFrame = m_simulationFrame;
            m_status.deathProgress = gameProgress >= 0 ? gameProgress : m_status.progress;
            m_status.deathReason = reason ? reason : "unknown";
        }
        m_died = true;
        m_status.died = true;
    }
    std::vector<MacroInput> const& macroInputs() const { return m_macro; }
    double macroTps() const { return m_macroTps; }
    std::filesystem::path const& macroPath() const { return m_macroPath; }

    void startAutoPlay(PlayLayer* playLayer);
    void autoPlayInject(PlayLayer* playLayer);
    void onGameUpdate();

    SolverStatus const& status() const { return m_status; }
    std::vector<TimedAction> const& solution() const { return m_solution; }
    std::string describe() const;
    std::string macroText() const;

private:
    struct Node {
        double score = 1e18;
        int addedClicks = 0;
        bool stateValid = false;
        double x = 0.0;
        double y = 0.0;
        double rotation = 0.0;
        double yVelocity = 0.0;
        std::vector<TimedAction> actions;
    };

    static bool plan(ActionType action, bool held, std::vector<bool>& events,
                     bool& nextHeld, int& downCount);

    bool step(PlayLayer* playLayer, std::vector<bool> const& events,
              bool replayMacroButton = false);
    bool advanceTo(PlayLayer* playLayer, int relativeFrame,
                   bool replayMacroWindow = false);
    int rel(PlayLayer* playLayer) const;
    bool project(PlayLayer* playLayer, double& score);
    void finish(PlayLayer* playLayer, bool solved, std::string message);
    bool expand(PlayLayer* playLayer, Node const& node, int& attempt,
                std::chrono::steady_clock::time_point deadline);
    bool validCandidate(Node const& candidate) const;
    std::string candidateKey(Node const& candidate) const;
    void buildPlayback();

    SolverConfig m_config;
    Target m_target;
    StateSnapshot m_start;
    std::vector<MacroInput> m_macro;
    double m_macroTps = 240.0;
    std::vector<std::vector<MacroInput>> m_macroByFrame;
    std::filesystem::path m_macroPath;

    std::vector<Node> m_beam;
    std::vector<Node> m_next;
    std::vector<Node> m_candidates;
    std::vector<bool> m_eventBuffer;
    Node m_candidate;
    Node m_expandingNode;
    int m_expandAttempt = 0;
    bool m_hasExpandingNode = false;
    size_t m_candidateActionIndex = 0;
    bool m_evaluating = false;
    std::unordered_set<std::string> m_seenCandidates;
    std::mt19937 m_rng{std::random_device{}()};
    size_t m_beamIndex = 0;
    int m_nextGeneratedPair = 1;
    int m_stagnantGenerations = 0;

    int m_frame = 0;
    int m_simulationFrame = 0;
    bool m_preparing = false;
    bool m_tickLogged = false;
    bool m_stepping = false;
    bool m_died = false;
    bool m_traceCaptured = false;
    bool m_traceFirstCandidate = false;
    bool m_frozen = false;
    bool m_autoPlay = false;
    bool m_windowStartHeld = false;

    std::vector<TimedAction> m_pending;
    std::vector<TimedAction> m_solution;
    std::map<int, std::vector<bool>> m_playback;
    int m_lastAutoProgress = -1;

    SolverStatus m_status;
    std::chrono::steady_clock::time_point m_startedAt;
    cocos2d::CCLayerColor* m_blackout{};
};

} // namespace align
