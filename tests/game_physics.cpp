#include "game.h"

#include <cassert>
#include <cmath>
#include <numbers>

namespace {
float angle_difference(float first, float second) {
    return std::abs(std::remainder(first - second, 2.0f * std::numbers::pi_v<float>));
}

void verify_top_wall_bounce() {
    pong::Game game(1, 2, 1, 10000, 80, 10, 0.0f, 1.0f, 1.05f, 10.0f, 42, 0, 1);
    game.ball.x = 5000.0f;
    game.ball.y = 1.01f;
    game.ball.x_vel = 0.0f;
    game.ball.y_vel = -10.0f;

    const auto result = game.step(pong::Move::NONE, pong::Move::NONE, 0.001f);
    assert(result.ball_y_vel > 0.0f);
    assert(std::abs(std::hypot(result.ball_x_vel, result.ball_y_vel) - 10.5f) < 1e-4f);
    assert(angle_difference(std::atan2(result.ball_y_vel, result.ball_x_vel), std::numbers::pi_v<float> / 2.0f)
        <= std::numbers::pi_v<float> / 18.0f + 1e-4f);
}

void verify_paddle_bounce() {
    pong::Game game(1, 10, 10000, 200, 10000, 30, 0.0f, 1.0f, 1.0f, 10.0f, 42, 0, 1);
    game.ball.x = 42.0f;
    game.ball.y = 5000.0f;
    game.ball.x_vel = -10.0f;
    game.ball.y_vel = 0.0f;

    const auto result = game.step(pong::Move::NONE, pong::Move::NONE, 0.002f);
    assert(result.ball_x_vel > 0.0f);
    assert(std::abs(std::hypot(result.ball_x_vel, result.ball_y_vel) - 10.0f) < 1e-4f);
    assert(angle_difference(std::atan2(result.ball_y_vel, result.ball_x_vel), 0.0f)
        <= std::numbers::pi_v<float> / 18.0f + 1e-4f);
}
}

int main() {
    verify_top_wall_bounce();
    verify_paddle_bounce();
}
