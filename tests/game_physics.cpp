#include "game.h"

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace {
float angle_difference(float first, float second) {
    return std::abs(std::remainder(first - second, 2.0f * std::numbers::pi_v<float>));
}

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void verify_top_wall_bounce() {
    pong::Game game(1, 2, 1, 10000, 80, 10, 0.0f, 1.0f, 1.05f, 10.0f, 42, 0, 1);
    game.ball.x = 5000.0f;
    game.ball.y = 1.01f;
    game.ball.x_vel = 0.0f;
    game.ball.y_vel = -10.0f;

    const auto result = game.step(pong::Move::NONE, pong::Move::NONE, 0.001f);
    require(result.ball_y_vel > 0.0f, "wall bounce must leave the wall");
    require(std::abs(std::hypot(result.ball_x_vel, result.ball_y_vel) - 10.5f) < 1e-4f,
        "wall bounce must preserve post-acceleration speed");
    require(angle_difference(std::atan2(result.ball_y_vel, result.ball_x_vel), std::numbers::pi_v<float> / 2.0f)
        <= std::numbers::pi_v<float> / 18.0f + 1e-4f, "wall bounce angle exceeds ten degrees");
}

void verify_paddle_bounce() {
    pong::Game game(1, 10, 10000, 200, 10000, 30, 0.0f, 1.0f, 1.0f, 10.0f, 42, 0, 1);
    game.ball.x = 42.0f;
    game.ball.y = 5000.0f;
    game.ball.x_vel = -10.0f;
    game.ball.y_vel = 0.0f;

    const auto result = game.step(pong::Move::NONE, pong::Move::NONE, 0.102f);
    require(result.ball_x_vel > 0.0f, "paddle bounce must leave the paddle");
    require(std::abs(std::hypot(result.ball_x_vel, result.ball_y_vel) - 10.0f) < 1e-4f,
        "paddle bounce must preserve post-acceleration speed");
    require(angle_difference(std::atan2(result.ball_y_vel, result.ball_x_vel), 0.0f)
        <= std::numbers::pi_v<float> / 18.0f + 1e-4f, "paddle bounce angle exceeds ten degrees");
}

void verify_shallow_wall_bounce_stays_outward() {
    for (std::uint64_t seed = 0; seed < 128; ++seed) {
        pong::Game game(1, 2, 1, 10000, 80, 10, 0.0f, 1.0f, 1.0f, 10.0f, seed, 0, 1);
        game.ball.x = 5000.0f;
        game.ball.y = 1.01f;
        game.ball.x_vel = 10.0f;
        game.ball.y_vel = -0.001f;

        const auto result = game.step(pong::Move::NONE, pong::Move::NONE, 10.001f);
        require(result.ball_y_vel > 0.0f, "shallow wall bounce must point away from the wall");
        require(std::abs(std::hypot(result.ball_x_vel, result.ball_y_vel) - 10.0f) < 1e-4f,
            "shallow wall bounce must preserve speed");
    }
}

void verify_boundary_and_time_zero_bounces() {
    pong::Game wall(1, 2, 1, 100, 80, 10, 0.0f, 1.0f, 1.0f, 8.0f, 42);
    wall.ball.x = 50.0f;
    wall.ball.y = 2.0f;
    wall.ball.x_vel = 0.0f;
    wall.ball.y_vel = -8.0f;
    const auto at_wall = wall.step(pong::Move::NONE, pong::Move::NONE, 0.125f);
    require(at_wall.ball_y == 1.0f && at_wall.ball_y_vel > 0.0f,
        "wall collision at the end of a step must reflect in that step");

    wall.ball.x_vel = 0.0f;
    wall.ball.y_vel = -8.0f;
    const auto away_from_wall = wall.step(pong::Move::NONE, pong::Move::NONE, 0.125f);
    require(away_from_wall.ball_y > 1.0f && away_from_wall.ball_y_vel > 0.0f,
        "wall collision at time zero must leave time to move away");

    pong::Game paddle(1, 10, 100, 200, 100, 30, 0.0f, 1.0f, 1.0f, 8.0f, 42);
    paddle.ball.x = 42.0f;
    paddle.ball.y = 50.0f;
    paddle.ball.x_vel = -8.0f;
    paddle.ball.y_vel = 0.0f;
    const auto at_paddle = paddle.step(pong::Move::NONE, pong::Move::NONE, 0.125f);
    require(at_paddle.ball_x == 41.0f && at_paddle.ball_x_vel > 0.0f && at_paddle.ball_contact == 1,
        "paddle collision at the end of a step must reflect and report contact");
}

void verify_terminal_impact_and_fresh_serve() {
    pong::Game game(1, 2, 1, 100, 80, 10, 0.0f, 1.0f, 1.0f, 8.0f, 42, 0, 1, 2, 1);
    auto& left = game.simulations[0].ball;
    auto& right = game.simulations[1].ball;
    left.x = 9.0f;
    right.x = 91.0f;
    left.y = right.y = 10.0f;
    left.x_vel = -8.0f;
    right.x_vel = 8.0f;
    left.y_vel = right.y_vel = 2.0f;

    const auto result = game.step({0, 0, 0, 0}, 1.0f);
    require(result.terminal_indices == std::vector<int>{0, 1}, "both exact-end goals must finish in row order");
    const auto& left_goal = result.terminal_states[0];
    const auto& right_goal = result.terminal_states[1];
    require(left_goal.game_over && left_goal.winner == 2 && left_goal.ball_x == 1.0f
        && left_goal.ball_y == 12.0f && left_goal.ball_x_vel == -8.0f && left_goal.ball_y_vel == 2.0f,
        "left terminal row must report the impact position and incoming velocity");
    require(right_goal.game_over && right_goal.winner == 1 && right_goal.ball_x == 99.0f
        && right_goal.ball_y == 12.0f && right_goal.ball_x_vel == 8.0f && right_goal.ball_y_vel == 2.0f,
        "right terminal row must report the impact position and incoming velocity");
    for (const auto& row : result.states) {
        require(!row.game_over && row.winner == 0 && row.ball_x == 50.0f && row.ball_y == 40.0f,
            "a finished row must return a fresh serve in the same step");
    }
}

void verify_measured_worker_thresholds() {
    using pong::detail::default_worker_count;
    require(default_worker_count(1) == 1 && default_worker_count(511) == 1, "small batches must use one thread");
    require(default_worker_count(512) == 2 && default_worker_count(1023) == 2, "512-game threshold must use two threads");
    require(default_worker_count(1024) == 6 && default_worker_count(2047) == 6, "1024-game threshold must use six threads");
    require(default_worker_count(2048) == 8 && default_worker_count(4096) == 8, "2048-game threshold must use eight threads");
    require(default_worker_count(pong::Game::serve_slots) == 8, "larger batches must use the last measured default");
}
}

int main() {
    verify_top_wall_bounce();
    verify_paddle_bounce();
    verify_shallow_wall_bounce_stays_outward();
    verify_boundary_and_time_zero_bounces();
    verify_terminal_impact_and_fresh_serve();
    verify_measured_worker_thresholds();
}
