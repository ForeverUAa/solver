#include "AlignmentSolver.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>

using namespace geode::prelude;

namespace align {

static double wrapDeg(double a) {
    if (!std::isfinite(a)) return 0.0;

    a = std::fmod(a + 180.0, 360.0);
    if (a < 0.0) a += 360.0;
    return a - 180.0;
}

static double positiveMod(double a, double b) {
    a = std::fmod(a, b);
    return a < 0.0 ? a + b : a;
}

static double circularDistance(double a, double b) {
    return std::abs(wrapDeg(a - b));
}

static double rotationExcess(Range const& r, double value) {
    if (!r.enabled) return 0.0;

    if (!std::isfinite(value) ||
        !std::isfinite(r.lo) ||
        !std::isfinite(r.hi)) {
        return std::numeric_limits<double>::infinity();
    }

    if (std::abs(r.hi - r.lo) >= 360.0)
        return 0.0;

    double start = wrapDeg(r.lo);
    double end = wrapDeg(r.hi);
    double angle = wrapDeg(value);

    double width = positiveMod(end - start, 360.0);
    double offset = positiveMod(angle - start, 360.0);

    if (offset <= width)
        return 0.0;

    return std::min(
        circularDistance(angle, start),
        circularDistance(angle, end)
    );
}

static double rotationScale(Range const& r) {
    if (std::abs(r.hi - r.lo) >= 360.0)
        return 360.0;

    double width = positiveMod(
        wrapDeg(r.hi) - wrapDeg(r.lo),
        360.0
    );

    return std::max(width, 1e-3);
}

static bool validRange(Range const& r, bool circular = false) {
    if (!r.enabled) return true;
    if (!std::isfinite(r.lo) || !std::isfinite(r.hi)) return false;

    return circular || r.lo <= r.hi;
}

static bool validConfig(SolverConfig const& c) {
    return c.windowStart >= 0 &&
           c.windowEnd >= c.windowStart &&
           c.evalFrame > c.windowEnd &&
           c.maxClicks >= 0 &&
           c.tps > 0 &&
           c.beamWidth > 0 &&
           c.maxNodes > 0;
}

char const* actionName(ActionType t) {
    switch (t) {
        case ActionType::None:    return "None";
        case ActionType::Press:   return "Hold (press)";
        case ActionType::Release: return "Release";
        case ActionType::Swift:   return "Swift Click";
        case ActionType::Unswift: return "Unswift";
        case ActionType::Double:  return "Double Click";
    }

    return "?";
}

double Target::distance(PlayerObject* p) const {
    if (!p)
        return std::numeric_limits<double>::infinity();

    double d = 0.0;

    auto acc = [&](Range const& r, double value) {
        if (!r.enabled) return;

        double e = r.excess(value);

        if (e > 0.0)
            d += std::log1p(e / r.scale());
    };

    acc(x, p->getPositionX());
    acc(y, p->getPositionY());
    acc(yvel, p->m_yVelocity);

    if (rot.enabled) {
        double e = rotationExcess(rot, p->getRotation());

        if (e > 0.0)
            d += std::log1p(e / rotationScale(rot));
    }

    return d;
}

bool AlignmentSolver::plan(
    ActionType t,
    bool held,
    std::vector<bool>& ev,
    bool& nh,
    int& downs
) {
    ev.clear();
    downs = 0;
    nh = held;

    switch (t) {
        case ActionType::None:
            return true;

        case ActionType::Press:
            if (held) return false;

            ev = {true};
            nh = true;
            downs = 1;
            return true;

        case ActionType::Release:
            if (!held) return false;

            ev = {false};
            nh = false;
            return true;

        case ActionType::Swift:
            if (held) return false;

            ev = {true, false};
            downs = 1;
            return true;

        case ActionType::Unswift:
            if (!held) return false;

            ev = {false, true};
            downs = 1;
            return true;

        case ActionType::Double:
            ev = held
                ? std::vector<bool>{false, true, false, true}
                : std::vector<bool>{true, false, true, false};

            downs = 2;
            return true;
    }

    return false;
}

int AlignmentSolver::rel(PlayLayer* pl) const {
    if (!pl || !m_start.valid()) return -1;

    return pl->m_gameState.m_currentProgress - m_start.progress();
}


bool AlignmentSolver::step(PlayLayer* pl, std::vector<bool> const& ev) {
    if (!pl || m_cfg.tps <= 0)
        return false;

    m_stepping = true;
    m_died = false;

    struct StepGuard {
        bool& stepping;

        ~StepGuard() {
            stepping = false;
        }
    } guard{m_stepping};

    try {
        for (bool down : ev)
            pl->queueButton(1, down, false, 0.0);

        int before = pl->m_gameState.m_currentProgress;
        m_status.lastProgressBefore = before;
        m_status.lastQueuedEvents = int(ev.size());
        m_status.lastStepCalls = 0;
        m_status.lastStepUsedProcessCommands = false;
        m_status.lastStepUsedUpdateFallback = false;
        float dt = 1.f / float(m_cfg.tps);

        ++m_status.lastStepCalls;
        m_status.lastStepUsedProcessCommands = true;
        pl->processCommands(dt, false, true);

        int after = pl->m_gameState.m_currentProgress;

        if (!m_died && after == before) {
            ++m_status.lastStepCalls;
            m_status.lastStepUsedUpdateFallback = true;
            pl->update(dt);

            after = pl->m_gameState.m_currentProgress;
        }

        if (!m_died && after == before) {
            for (int i = 0; i < 8 && after == before && !m_died; ++i) {
                ++m_status.lastStepCalls;
                pl->update(dt / 4.f);
                after = pl->m_gameState.m_currentProgress;
            }
        }

        int after2 = pl->m_gameState.m_currentProgress;
        m_status.lastProgressAfter = after2;
        m_status.progress = after2;
        m_status.relativeProgress = rel(pl);
        m_status.lastStepDied = m_died;
        m_status.lastStepAdvanced = after2 > before;

        log::debug("[Align] step dt={} before={} after={} relative={} queued={} died={}",
            dt, before, after2, m_status.relativeProgress,
            m_status.lastQueuedEvents, m_died);

        if (m_died)
            return false;

        if (after2 < before)
            return false;

        return after2 > before;
    }
    catch (...) {
        m_died = true;
        return false;
    }
}


bool AlignmentSolver::project(PlayLayer* pl, double& dist) {
    static const std::vector<bool> none;

    if (!pl) return false;

    while (rel(pl) < m_cfg.evalFrame) {
        if (!step(pl, none))
            return false;
    }

    PlayerObject* p =
        (m_target.usePlayer2 && pl->m_gameState.m_isDualMode)
            ? pl->m_player2
            : pl->m_player1;

    dist = m_target.distance(p);

    return std::isfinite(dist);
}

bool AlignmentSolver::setStart(PlayLayer* pl) {
    if (!pl) return false;

    m_start = StateSnapshot::capture(pl);
    m_status = {};

    m_status.message = m_start.valid()
        ? "Start state set"
        : "Capture failed";

    return m_start.valid();
}

bool AlignmentSolver::begin(
    PlayLayer* pl,
    SolverConfig const& cfg,
    Target const& t
) {
    m_status = {};

    if (!pl || !m_start.valid()) {
        m_status.message = "Set a start state first";
        return false;
    }

    if (!validConfig(cfg)) {
        m_status.message = "Invalid search settings";
        return false;
    }

    if (!t.x.enabled && !t.y.enabled &&
        !t.rot.enabled && !t.yvel.enabled) {
        m_status.message = "Enable at least one target range";
        return false;
    }

    if (!validRange(t.x) ||
        !validRange(t.y) ||
        !validRange(t.yvel) ||
        !validRange(t.rot, true)) {
        m_status.message = "Invalid target range";
        return false;
    }

    m_cfg = cfg;
    m_target = t;

    m_solution.clear();
    m_pending.clear();
    m_playback.clear();
    m_autoplay = false;

    m_beam.clear();
    m_next.clear();
    m_idx = 0;
    m_nodesGenerated = 0;
    m_nodeLimitReached = false;

    m_status.lastRestoreSucceeded = false;
    m_status.lastProjectSucceeded = false;
    m_status.lastStepUsedProcessCommands = false;
    m_status.lastStepUsedUpdateFallback = false;
    m_status.lastStepCalls = 0;
    m_status.lastSnapshotProgress = -1;
    m_status.survivingBranches = 0;
    m_status.branchesWithRestoreFailure = 0;
    m_status.branchesWithStepFailure = 0;
    m_status.branchesWithProjectFailure = 0;
    m_status.lastAction.clear();

    if (!m_start.restore(pl)) {
        m_status.message = "Could not restore start state";
        return false;
    }

    m_status.running = true;
    m_status.message = "Preparing start frame...";
    log::debug("[Align] begin start={} end={} eval={} progress={}",
        cfg.windowStart, cfg.windowEnd, cfg.evalFrame,
        pl->m_gameState.m_currentProgress);

    m_status.frame = cfg.windowStart;
    m_status.frozen = true;
    m_status.preparing = true;
    m_status.startValid = m_start.valid();
    m_status.startProgress = m_start.valid() ? m_start.progress() : -1;
    m_status.progress = pl->m_gameState.m_currentProgress;
    m_status.relativeProgress = rel(pl);
    m_status.lastStepAdvanced = false;
    m_status.lastStepDied = false;

    m_frame = cfg.windowStart;

    return true;
}

void AlignmentSolver::expand(PlayLayer* pl, Node const& n) {
    static const ActionType all[] = {
        ActionType::None,
        ActionType::Press,
        ActionType::Release,
        ActionType::Swift,
        ActionType::Unswift,
        ActionType::Double
    };

    std::vector<bool> ev;

    for (ActionType t : all) {
        if (m_nodeLimitReached) return;

        if (t == ActionType::Swift && !m_cfg.allowSwift) continue;
        if (t == ActionType::Unswift && !m_cfg.allowUnswift) continue;
        if (t == ActionType::Double && !m_cfg.allowDouble) continue;

        bool nh;
        int downs;

        if (!plan(t, n.held, ev, nh, downs)) continue;
        if (n.clicks + downs > m_cfg.maxClicks) continue;

        if (m_cfg.strategy == Strategy::Exhaustive &&
            m_nodesGenerated >= m_cfg.maxNodes) {
            m_nodeLimitReached = true;
            return;
        }

        m_status.lastAction = actionName(t);
        m_status.branchActionFrame = m_frame;

        if (!n.snap.restore(pl)) {
            ++m_status.branchesWithRestoreFailure;
            m_status.lastRestoreSucceeded = false;
            m_status.message = "Snapshot restore failed while expanding "
                             + std::string(actionName(t));
            m_status.lastSnapshotProgress = m_status.progress;
            continue;
        }

        m_status.lastRestoreSucceeded = true;
        m_status.lastSnapshotProgress = pl->m_gameState.m_currentProgress;

        ++m_status.iterations;
        ++m_nodesGenerated;

        if (!step(pl, ev)) {
            ++m_status.branchesWithStepFailure;
            continue;
        }

        Node c;
        c.snap = StateSnapshot::capture(pl);

        if (!c.snap.valid())
            continue;

        c.held = nh;
        c.clicks = n.clicks + downs;
        c.acts = n.acts;

        if (t != ActionType::None)
            c.acts.push_back({m_frame, t});

        double d;

        if (!project(pl, d)) {
            ++m_status.branchesWithProjectFailure;
            m_status.lastProjectSucceeded = false;
            continue;
        }

        m_status.lastProjectSucceeded = true;
        ++m_status.survivingBranches;

        c.score = d;
        m_status.best = std::min(m_status.best, d);

        if (d <= 0.0) {
            m_pending = c.acts;
            m_status.solved = true;
            return;
        }

        m_next.push_back(std::move(c));
    }
}

void AlignmentSolver::advanceFrame() {
    if (m_cfg.strategy == Strategy::Beam) {
        std::sort(
            m_next.begin(),
            m_next.end(),
            [](Node const& a, Node const& b) {
                return a.score < b.score;
            }
        );

        if (m_next.size() > m_cfg.beamWidth)
            m_next.resize(m_cfg.beamWidth);
    }

    m_beam = std::move(m_next);
    m_next.clear();

    m_idx = 0;
    ++m_frame;
}

void AlignmentSolver::tick(PlayLayer* pl, double budgetMs) {
    if (!m_status.running || !pl) return;

    static uint64_t tickLogCounter = 0;
    if (++tickLogCounter == 1 || tickLogCounter % 100 == 0) {
        log::debug("[Align] tick {} progress={} rel={} preparing={} iterations={} beam={}",
            tickLogCounter, pl->m_gameState.m_currentProgress, rel(pl),
            m_preparing, m_status.iterations, m_beam.size());
    }

    m_status.frozen = m_frozen;
    m_status.stepping = m_stepping;
    m_status.preparing = m_preparing;
    m_status.nodeLimitReached = m_nodeLimitReached;
    m_status.startValid = m_start.valid();
    m_status.startProgress = m_start.valid() ? m_start.progress() : -1;
    m_status.progress = pl->m_gameState.m_currentProgress;
    m_status.relativeProgress = rel(pl);
    m_status.beamSize = m_beam.size();
    m_status.nextSize = m_next.size();
    m_status.beamIndex = m_idx;
    m_status.nodesGenerated = m_nodesGenerated;

    if (m_preparing) {
        m_status.message = "Preparing start frame "
                         + std::to_string(m_start.progress())
                         + " to input window "
                         + std::to_string(m_cfg.windowStart)
                         + " (progress "
                         + std::to_string(rel(pl))
                         + ")";

        auto start = std::chrono::steady_clock::now();
        static const std::vector<bool> none;

        while (m_status.running && rel(pl) < m_cfg.windowStart) {
            if (!step(pl, none)) {
                finish(pl, false,
                    m_died
                        ? "Player died before reaching the input window"
                        : "Could not advance to the input window");
                break;
            }

            auto elapsed = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start
            ).count();

            if (elapsed > std::max(0.0, budgetMs))
                break;
        }

        if (m_status.running) {
            int reached = rel(pl);

            if (reached < m_cfg.windowStart) {
                m_status.elapsedSec = std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - m_t0
                ).count();
                return;
            }

            if (reached != m_cfg.windowStart) {
                m_status.message = "Input window crossed: reached "
                                 + std::to_string(reached)
                                 + ", requested "
                                 + std::to_string(m_cfg.windowStart);
            }

            Node root;
            root.snap = StateSnapshot::capture(pl);

            if (!root.snap.valid()) {
                finish(pl, false, "Could not capture search state");
                return;
            }

            root.held = root.snap.held();
            m_beam.push_back(std::move(root));
            m_preparing = false;
            m_status.message = "Search ready at frame "
                             + std::to_string(m_cfg.windowStart);
        }
    }

    if (!m_status.running)
        return;

    m_status.message = "Searching frame " + std::to_string(m_frame)
                     + " / " + std::to_string(m_cfg.windowEnd)
                     + "; evaluating at " + std::to_string(m_cfg.evalFrame);

    auto start = std::chrono::steady_clock::now();

    auto over = [&] {
        return std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start
        ).count() > std::max(0.0, budgetMs);
    };

    while (m_status.running && !over()) {
        if (m_nodeLimitReached) {
            finish(pl, false, "Exhaustive node limit reached");
            break;
        }

        if (m_idx >= m_beam.size()) {
            advanceFrame();

            if (m_beam.empty()) {
                finish(pl, false, "Every branch died or was pruned");
                break;
            }

            if (m_frame > m_cfg.windowEnd) {
                finish(
                    pl,
                    false,
                    "No solution in window (try wider window / more clicks / beam)"
                );
                break;
            }

            continue;
        }

        expand(pl, m_beam[m_idx++]);

        if (m_status.solved) {
            finish(pl, true, "Solution found");
            break;
        }
    }

    m_status.frame = m_frame;
    m_status.elapsedSec = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - m_t0
    ).count();
}

void AlignmentSolver::finish(
    PlayLayer* pl,
    bool solved,
    std::string msg
) {
    m_status.running = false;
    m_status.solved = solved;
    m_preparing = false;
    m_status.stepping = m_stepping;
    m_status.preparing = false;
    m_status.frozen = m_frozen;
    m_status.nodeLimitReached = m_nodeLimitReached;
    m_status.startValid = m_start.valid();
    m_status.startProgress = m_start.valid() ? m_start.progress() : -1;
    m_status.beamSize = m_beam.size();
    m_status.nextSize = m_next.size();
    m_status.beamIndex = m_idx;
    m_status.nodesGenerated = m_nodesGenerated;

    m_status.message = std::move(msg);

    if (solved) {
        m_solution = m_pending;
        buildPlayback();
    }

    m_beam.clear();
    m_next.clear();
    m_idx = 0;

    if (pl && m_start.valid() && !m_start.restore(pl))
        m_status.message += " (start restore failed)";
}

void AlignmentSolver::stop(PlayLayer* pl, std::string msg) {
    if (m_status.running)
        finish(pl, false, std::move(msg));
}

void AlignmentSolver::buildPlayback() {
    m_playback.clear();

    bool held = m_start.held();
    std::vector<bool> ev;
    bool nh;
    int downs;

    for (auto const& a : m_solution) {
        if (!plan(a.type, held, ev, nh, downs))
            continue;

        m_playback[a.frame] = ev;
        held = nh;
    }
}

void AlignmentSolver::startAutoPlay(PlayLayer* pl) {
    if (!m_status.solved || !pl || !m_start.valid())
        return;

    if (!m_start.restore(pl))
        return;

    m_lastInjected = -1;
    m_autoplay = true;
    m_frozen = false;
}

void AlignmentSolver::autoPlayInject(PlayLayer* pl) {
    if (!m_autoplay || m_stepping || !pl)
        return;

    int r = rel(pl);

    if (r > m_cfg.evalFrame) {
        m_autoplay = false;
        return;
    }

    if (r == m_lastInjected)
        return;

    m_lastInjected = r;

    auto it = m_playback.find(r);

    if (it != m_playback.end()) {
        for (bool down : it->second)
            pl->queueButton(1, down, false, 0.0);
    }
}

void AlignmentSolver::clear() {
    m_autoplay = false;
    m_preparing = false;
    m_stepping = false;
    m_frozen = false;
    m_died = true;

    m_start.release();

    for (auto& n : m_beam)
        n.snap.release();

    for (auto& n : m_next)
        n.snap.release();

    m_start = StateSnapshot{};

    m_beam.clear();
    m_next.clear();
    m_solution.clear();
    m_pending.clear();
    m_playback.clear();

    m_status = {};

    m_idx = 0;
    m_nodesGenerated = 0;
    m_frame = 0;
    m_lastInjected = -1;

    m_nodeLimitReached = false;
    m_autoplay = false;
    m_preparing = false;
    m_frozen = false;
    m_stepping = false;
    m_died = false;
}

std::string AlignmentSolver::describe() const {
    if (m_solution.empty()) {
        return m_status.solved
            ? "Solved with no inputs (just coast)"
            : "";
    }

    std::ostringstream o;

    bool held = m_start.held();
    std::vector<bool> ev;
    bool nh;
    int downs;

    for (auto const& a : m_solution) {
        if (!plan(a.type, held, ev, nh, downs))
            continue;

        o << "Frame "
          << (m_start.progress() + a.frame)
          << ": "
          << actionName(a.type)
          << "\n";

        held = nh;
    }

    return o.str();
}

std::string AlignmentSolver::macroText() const {
    std::ostringstream o;

    o << "# Alignment Solver | start step "
      << m_start.progress()
      << " | tps "
      << m_cfg.tps
      << "\n";

    o << "# <absolute step> <button> <down|up>\n";

    for (auto const& [f, evs] : m_playback) {
        for (bool down : evs) {
            o << (m_start.progress() + f)
              << " 1 "
              << (down ? "down" : "up")
              << "\n";
        }
    }

    return o.str();
}

} // namespace align
