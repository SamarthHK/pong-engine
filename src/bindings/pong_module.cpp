//
// Created by munna-01 on 10/22/26.
//
#include <pybind11/pybind11.h>
#include <pybind11/numpy.h>
#include <pybind11/stl.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#ifdef PONG_ENABLE_STEP_TEST_HOOKS
#include <chrono>
#include <condition_variable>
#include <mutex>
#endif
#include <utility>
#include "game.h"

namespace py = pybind11;

namespace {
class StepGuard {
public:
    explicit StepGuard(std::atomic_flag& stepping) : stepping(stepping) {
        if (stepping.test_and_set(std::memory_order_acquire)) {
            throw std::runtime_error("overlapping step calls on one simulator are not allowed");
        }
    }
    ~StepGuard() { stepping.clear(std::memory_order_release); }
    StepGuard(const StepGuard&) = delete;
    StepGuard& operator=(const StepGuard&) = delete;

private:
    std::atomic_flag& stepping;
};

#ifdef PONG_ENABLE_STEP_TEST_HOOKS
class StepTestLatch {
public:
    void arm() {
        std::lock_guard lock(mutex);
        armed = true;
    }

    void pause_if_armed() {
        std::unique_lock lock(mutex);
        if (!armed || paused) return;
        paused = true;
        changed.notify_all();
        changed.wait(lock, [this] { return !armed; });
        paused = false;
    }

    bool wait_for_pause() {
        py::gil_scoped_release release;
        std::unique_lock lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(5), [this] { return paused; });
    }

    void resume() {
        std::lock_guard lock(mutex);
        armed = false;
        changed.notify_all();
    }

private:
    std::mutex mutex;
    std::condition_variable changed;
    bool armed = false;
    bool paused = false;
};
#endif

template<class Simulator>
struct PythonSimulator : Simulator {
    using Simulator::Simulator;
    std::atomic_flag stepping{};
#ifdef PONG_ENABLE_STEP_TEST_HOOKS
    StepTestLatch test_latch;
#endif

    template<class Step>
    auto run_native(Step&& step) {
        py::gil_scoped_release release;
#ifdef PONG_ENABLE_STEP_TEST_HOOKS
        test_latch.pause_if_armed();
#endif
        return std::forward<Step>(step)();
    }
};

#ifdef PONG_ENABLE_STEP_TEST_HOOKS
template<class Simulator>
void bind_test_latch(py::class_<Simulator>& binding) {
    binding
        .def("_arm_step_pause", [](Simulator& simulator) { simulator.test_latch.arm(); })
        .def("_wait_for_step_pause", [](Simulator& simulator) { return simulator.test_latch.wait_for_pause(); })
        .def("_resume_step", [](Simulator& simulator) { simulator.test_latch.resume(); });
}
#endif

float checked_timestep(double timestep) {
    if (!std::isfinite(timestep) || timestep < 0 || timestep > std::numeric_limits<float>::max()) {
        throw py::value_error("delta_time must be finite, nonnegative, and within the float32 range");
    }
    return static_cast<float>(timestep);
}

void check_action_shape(const py::array& actions, py::ssize_t count) {
    if (actions.ndim() != 2 || actions.shape(0) != count || actions.shape(1) != 2) {
        throw py::value_error("actions must have shape (concurrent_sims, 2)");
    }
}

template<class Integer>
std::vector<int> copy_moves(const py::array& actions) {
    const auto* data = static_cast<const char*>(actions.data());
    std::vector<int> moves;
    moves.reserve(actions.size());
    for (py::ssize_t index = 0; index < actions.size(); ++index) {
        Integer move;
        std::memcpy(&move, data + index * sizeof(Integer), sizeof(Integer));
        if (std::cmp_less(move, -1) || std::cmp_greater(move, 1)) {
            throw py::value_error("moves must be -1, 0, or 1");
        }
        moves.push_back(static_cast<int>(move));
    }
    return moves;
}

template<class Integer>
std::vector<int> copy_legacy_moves(const py::array& actions) {
    auto contiguous = py::array_t<Integer, py::array::c_style | py::array::forcecast>::ensure(actions);
    if (!contiguous) {
        throw py::type_error("could not read integer actions");
    }
    return copy_moves<Integer>(contiguous);
}

py::array_t<float> observations(const std::vector<pong::StepResult>& rows) {
    py::array_t<float> states({static_cast<py::ssize_t>(rows.size()), py::ssize_t(13)});
    auto* output = states.mutable_data();
    for (const auto& row : rows) {
        const float values[] = {
            row.ball_x, row.ball_y, row.ball_x_vel, row.ball_y_vel,
            row.player_one_x, row.player_one_y, row.player_one_y_vel,
            row.player_two_x, row.player_two_y, row.player_two_y_vel,
            static_cast<float>(row.ball_contact), static_cast<float>(row.winner),
            static_cast<float>(row.game_over)
        };
        output = std::copy_n(values, 13, output);
    }
    return states;
}
}

PYBIND11_MODULE(pong_module, m) {
    m.attr("UP") = 1;
    m.attr("NONE") = 0;
    m.attr("DOWN") = -1;
    py::enum_<pong::Move>(m, "Move")
        .value("UP", pong::Move::UP)
        .value("NONE", pong::Move::NONE)
        .value("DOWN", pong::Move::DOWN)
        .export_values();

    py::class_<pong::StepResult>(m, "StepResult")
        .def_readonly("ball_x", &pong::StepResult::ball_x)
        .def_readonly("ball_y", &pong::StepResult::ball_y)
        .def_readonly("ball_x_vel", &pong::StepResult::ball_x_vel)
        .def_readonly("ball_y_vel", &pong::StepResult::ball_y_vel)
        .def_readonly("player_one_x", &pong::StepResult::player_one_x)
        .def_readonly("player_one_y", &pong::StepResult::player_one_y)
        .def_readonly("player_one_y_vel", &pong::StepResult::player_one_y_vel)
        .def_readonly("player_two_x", &pong::StepResult::player_two_x)
        .def_readonly("player_two_y", &pong::StepResult::player_two_y)
        .def_readonly("player_two_y_vel", &pong::StepResult::player_two_y_vel)
        .def_readonly("ball_contact", &pong::StepResult::ball_contact)
        .def_readonly("winner", &pong::StepResult::winner)
        .def_readonly("game_over", &pong::StepResult::game_over);

    using PythonGame = PythonSimulator<pong::Game>;
    auto game_binding = py::class_<PythonGame>(m, "Game");
    game_binding
        .def(py::init([](int ball_radius, int player_width, int player_height, int field_width, int field_height,
             int player_offset, float player_accel, float player_top_speed, float ball_accel, float ball_vel,
             std::optional<std::uint64_t> seed, int concurrent_sims, std::optional<int> num_threads) {
                 if (concurrent_sims < 1 || concurrent_sims > static_cast<int>(pong::Game::serve_slots)) {
                     throw py::value_error("concurrent_sims must be between 1 and 1048576");
                 }
                 return std::make_unique<PythonGame>(ball_radius, player_width, player_height, field_width,
                     field_height, player_offset, player_accel, player_top_speed, ball_accel, ball_vel,
                     seed, 0, 1, concurrent_sims, num_threads.value_or(0));
             }),
             py::arg("ball_radius") = 10,
             py::arg("player_width") = 10,
             py::arg("player_height") = 100,
             py::arg("field_width") = 640,
             py::arg("field_height") = 480,
             py::arg("player_offset") = 80,
             py::arg("player_accel") = 2000.0f,
             py::arg("player_top_speed") = 500.0f,
             py::arg("ball_accel") = 1.05f,
             py::arg("ball_vel") = 170.0f,
             py::kw_only(), py::arg("seed") = py::none(),
             py::arg("concurrent_sims") = 1, py::arg("num_threads") = py::none())
        .def("step", [](PythonGame& game, pong::Move first, pong::Move second, double timestep) {
            const StepGuard guard(game.stepping);
            const float dt = checked_timestep(timestep);
            return game.run_native([&] { return game.step(first, second, dt); });
        },
             py::arg("player_one_move"),
             py::arg("player_two_move"),
             py::arg("delta_time"))
        .def_property_readonly("concurrent_sims", [](const PythonGame& game) { return game.concurrent_sims; })
        .def_property_readonly("num_threads", [](const PythonGame& game) { return game.num_threads; })
        .def("step", [](PythonGame& game, const py::array& actions, double timestep) {
            const StepGuard guard(game.stepping);
            const float dt = checked_timestep(timestep);
            check_action_shape(actions, game.concurrent_sims);
            if ((actions.flags() & py::array::c_style) == 0) {
                throw py::value_error("actions must be C-contiguous");
            }
            const bool int8_actions = py::isinstance<py::array_t<std::int8_t>>(actions);
            if (!int8_actions && !py::isinstance<py::array_t<std::int64_t>>(actions)) {
                throw py::type_error("actions must use int8 or int64 dtype");
            }
            const auto values = int8_actions ? copy_moves<std::int8_t>(actions) : copy_moves<std::int64_t>(actions);
            const auto result = game.run_native([&] { return game.step(values, dt); });
            py::object ids = py::none();
            if (!result.terminal_indices.empty()) {
                py::array_t<py::ssize_t> indices(result.terminal_indices.size());
                std::copy(result.terminal_indices.begin(), result.terminal_indices.end(), indices.mutable_data());
                ids = std::move(indices);
            }
            return py::make_tuple(observations(result.states), ids, observations(result.terminal_states));
        }, py::arg("actions").noconvert(), py::arg("delta_time"));
    m.attr("STATE_COLUMNS") = py::make_tuple("ball_x", "ball_y", "ball_x_vel", "ball_y_vel", "player_one_x", "player_one_y", "player_one_y_vel", "player_two_x", "player_two_y", "player_two_y_vel", "ball_contact", "winner", "game_over");
    using PythonBatch = PythonSimulator<pong::Batch>;
    auto batch_binding = py::class_<PythonBatch>(m, "Batch");
    batch_binding
        .def(py::init<unsigned, std::uint64_t>(), py::arg("concurrent_sims"), py::arg("seed") = 0)
        .def("step", [](PythonBatch& batch, const py::object& input, double timestep) {
            const StepGuard guard(batch.stepping);
            const float dt = checked_timestep(timestep);
            const auto actions = py::array::ensure(input);
            if (!actions) {
                throw py::type_error("actions must be an integer array");
            }
            check_action_shape(actions, static_cast<py::ssize_t>(batch.games.size()));
            const char kind = actions.dtype().kind();
            if (kind != 'i' && kind != 'u') {
                throw py::type_error("actions must be an integer array");
            }
            const auto values = kind == 'i' ? copy_legacy_moves<std::int64_t>(actions)
                                           : copy_legacy_moves<std::uint64_t>(actions);
            return observations(batch.run_native([&] { return batch.step(values, dt); }));
        }, py::arg("actions"), py::arg("delta_time"));
#ifdef PONG_ENABLE_STEP_TEST_HOOKS
    bind_test_latch(game_binding);
    bind_test_latch(batch_binding);
#endif
}
