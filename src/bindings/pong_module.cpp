//
// Created by munna-01 on 10/22/26.
//
#include <pybind11/pybind11.h>
#include <pybind11/numpy.h>
#include <pybind11/stl.h>
#include "game.h"

namespace py = pybind11;

PYBIND11_MODULE(pong_module, m) {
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

    py::class_<pong::Game>(m, "Game")
        .def(py::init<int, int, int, int, int, int, float, float, float, float, std::optional<std::uint64_t>, unsigned, unsigned, int, int>(),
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
             py::arg("seed") = py::none(), py::arg("row") = 0, py::arg("count") = 1,
             py::arg("concurrent_sims") = 0, py::arg("num_threads") = 0)
        .def("step", static_cast<pong::StepResult (pong::Game::*)(pong::Move,pong::Move,float)>(&pong::Game::step),
             py::arg("player_one_move"),
             py::arg("player_two_move"),
             py::arg("delta_time"))
        .def_property_readonly("concurrent_sims", [](const pong::Game& game){ return game.concurrent_sims; })
        .def_property_readonly("num_threads", [](const pong::Game& game){ return game.num_threads; })
        .def("step", [](pong::Game& game, py::array actions, float dt) {
            auto info = actions.request();
            if (info.ndim != 2 || info.shape[0] != game.concurrent_sims || info.shape[1] != 2) throw py::value_error("actions must have shape (concurrent_sims, 2)");
            if (!py::isinstance<py::array_t<std::int8_t>>(actions) && !py::isinstance<py::array_t<std::int64_t>>(actions)) throw py::type_error("actions must use int8 or int64 dtype");
            if ((info.shape[1] > 0 && info.strides[1] != static_cast<py::ssize_t>(info.itemsize)) || info.strides[0] != 2 * static_cast<py::ssize_t>(info.itemsize)) throw py::value_error("actions must be C-contiguous");
            std::vector<int> values(info.size);
            if (info.itemsize == 1) { auto* data = static_cast<std::int8_t*>(info.ptr); std::copy(data, data + info.size, values.begin()); }
            else { auto* data = static_cast<std::int64_t*>(info.ptr); std::copy(data, data + info.size, values.begin()); }
            pong::Game::BatchResult result;
            { py::gil_scoped_release release; result = game.step(values, dt); }
            auto convert = [](const std::vector<pong::StepResult>& rows) {
                py::array_t<float> out({static_cast<py::ssize_t>(rows.size()), py::ssize_t(13)}); auto v=out.mutable_unchecked<2>();
                for (py::ssize_t i=0;i<v.shape(0);++i) { const auto&s=rows[i]; float r[]={s.ball_x,s.ball_y,s.ball_x_vel,s.ball_y_vel,s.player_one_x,s.player_one_y,s.player_one_y_vel,s.player_two_x,s.player_two_y,s.player_two_y_vel,float(s.ball_contact),float(s.winner),float(s.game_over)}; for(int j=0;j<13;++j)v(i,j)=r[j]; } return out;
            };
            py::object ids = result.terminal_indices.empty() ? py::none() : py::cast(result.terminal_indices);
            return py::make_tuple(convert(result.states), ids, convert(result.terminal_states));
        });
    m.attr("STATE_COLUMNS") = py::make_tuple("ball_x", "ball_y", "ball_x_vel", "ball_y_vel", "player_one_x", "player_one_y", "player_one_y_vel", "player_two_x", "player_two_y", "player_two_y_vel", "ball_contact", "winner", "game_over");
    py::class_<pong::Batch>(m, "Batch")
        .def(py::init<unsigned, std::uint64_t>(), py::arg("concurrent_sims"), py::arg("seed") = 0)
        .def("step", [](pong::Batch& batch, py::array_t<int, py::array::c_style | py::array::forcecast> actions, float dt) {
            auto info = actions.request();
            if (info.ndim != 2 || info.shape[0] != static_cast<py::ssize_t>(batch.games.size()) || info.shape[1] != 2)
                throw py::value_error("actions must have shape (concurrent_sims, 2)");
            std::vector<int> values(static_cast<int*>(info.ptr), static_cast<int*>(info.ptr) + info.size);
            std::vector<pong::StepResult> results;
            { py::gil_scoped_release release; results = batch.step(values, dt); }
            py::array_t<float> states({static_cast<py::ssize_t>(results.size()), py::ssize_t(13)});
            auto out = states.mutable_unchecked<2>();
            for (py::ssize_t i=0;i<out.shape(0);++i) { const auto& s=results[i]; float row[]={s.ball_x,s.ball_y,s.ball_x_vel,s.ball_y_vel,s.player_one_x,s.player_one_y,s.player_one_y_vel,s.player_two_x,s.player_two_y,s.player_two_y_vel,float(s.ball_contact),float(s.winner),float(s.game_over)}; for(int j=0;j<13;++j) out(i,j)=row[j]; }
            return states;
        });
}
