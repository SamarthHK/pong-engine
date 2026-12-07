//
// Created by munna-01 on 8/19/26.
//

#ifndef PONG_GAME_H
#define PONG_GAME_H

#include "./state_files/umbrella_header.h"
#include "./move.h"
#include "state_files/wall.h"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>
#include <memory>

using namespace pong::state_files;

namespace pong {
    namespace detail {
        unsigned default_worker_count(std::size_t batch_size);
    }

    struct StepResult {
        float ball_x = 0;
        float ball_y = 0;
        float ball_x_vel = 0;
        float ball_y_vel = 0;
        float player_one_x = 0;
        float player_one_y = 0;
        float player_one_y_vel = 0;
        float player_two_x = 0;
        float player_two_y = 0;
        float player_two_y_vel = 0;
        int ball_contact = 0;
        int winner = 0;
        bool game_over = false;
    };

    class Game {
    public:
        FieldData field;
        BallData ball;
        PlayerData player_one, player_two;
        bool game_over = false;
        Game(int ball_radius = 5, int player_width = 10, int player_height = 40, int field_width = 120, int field_height = 80, int player_offset = 30, float player_accel = 3, float player_top_speed = 10, float ball_accel = 1.05, float ball_vel = 10,
             std::optional<std::uint64_t> seed = {}, unsigned row = 0, unsigned count = 1, int concurrent_sims = 0, int num_threads = 0);
        StepResult step(Move player_one_move, Move player_two_move, float delta_time);
        struct BatchResult { std::vector<StepResult> states, terminal_states; std::vector<int> terminal_indices; };
        BatchResult step(const std::vector<int>& actions, float delta_time);
        int concurrent_sims = 1;
        int num_threads = 0;
        std::vector<Game> simulations;
        bool is_batch() const { return !simulations.empty(); }
        static constexpr unsigned serve_slots = 1u << 20;
        StepResult reset();
    private:
        Box field_walls, p1_walls, p2_walls;
        int winner = 0;
        PhysicsData physics;
        std::minstd_rand random;
        unsigned row, count;
        StepResult state(int ball_contact) const;
        int move_ball(float delta_time);
        void move_player(PlayerData &player,Box &walls, Move move, float delta_time);
    };

    class Batch {
    public:
        std::vector<Game> games;
        explicit Batch(unsigned count, std::uint64_t seed = 0);
        std::vector<StepResult> step(const std::vector<int>& actions, float delta_time);
    };
}

#endif //PONG_GAME_H
