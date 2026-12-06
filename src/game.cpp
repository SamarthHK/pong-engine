//
// Created by munna-01 on 8/19/26.
//

#include "game.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <thread>
#include <queue>
#include <future>
#include <functional>
#include <condition_variable>
#include <mutex>

using namespace pong::state_files;

namespace pong {
    namespace {
        class WorkerPool {
            std::mutex mutex;
            std::condition_variable ready;
            std::queue<std::function<void()>> tasks;
            bool stopping = false;
            std::vector<std::thread> workers;
        public:
            WorkerPool() {
                const unsigned count = std::thread::hardware_concurrency() > 1 ? std::thread::hardware_concurrency() - 1 : 1;
                for (unsigned i = 0; i < count; ++i) workers.emplace_back([this] {
                    for (;;) {
                        std::function<void()> task;
                        { std::unique_lock lock(mutex); ready.wait(lock, [&]{ return stopping || !tasks.empty(); });
                          if (stopping && tasks.empty()) return; task = std::move(tasks.front()); tasks.pop(); }
                        task();
                    }
                });
            }
            ~WorkerPool() { { std::lock_guard lock(mutex); stopping = true; } ready.notify_all(); for(auto& worker:workers) worker.join(); }
            template<class F> auto submit(F&& f) {
                using Result = std::invoke_result_t<F>;
                auto task = std::make_shared<std::packaged_task<Result()>>(std::forward<F>(f));
                auto future = task->get_future();
                { std::lock_guard lock(mutex); tasks.emplace([task]{ (*task)(); }); }
                ready.notify_one(); return future;
            }
        };
        WorkerPool& worker_pool() { static WorkerPool pool; return pool; }
    }
    Game::Game(int ball_radius, int player_width, int player_height, int field_width, int field_height, int player_offset,
             float player_accel, float player_top_speed, float ball_accel, float ball_vel,
             std::optional<std::uint64_t> seed, unsigned row, unsigned count, int concurrent_sims, int num_threads)
        : row(row), count(count), concurrent_sims(concurrent_sims), num_threads(num_threads) {
        if (concurrent_sims < 0 || concurrent_sims > static_cast<int>(serve_slots) || num_threads < 0)
            throw std::invalid_argument("concurrent_sims must be positive and num_threads cannot be negative");
        if (concurrent_sims > 0 && (!std::isfinite(ball_vel) || ball_vel <= 0.0f || std::fpclassify(ball_vel) != FP_NORMAL))
            throw std::invalid_argument("batch ball_vel must be a positive normal float32 value");
        const bool requested_batch = concurrent_sims > 0;
        this->concurrent_sims = std::max(1, concurrent_sims);
        const std::uint64_t value = seed ? *seed : std::random_device{}();
        std::seed_seq source{static_cast<unsigned>(value), static_cast<unsigned>(value >> 32), row};
        random.seed(source);
        ball.radius = ball_radius;
        ball.vel = ball_vel;

        field.field_width = field_width;
        field.field_height = field_height;
        field.player_offset = player_offset;

        player_one.width = player_width;
        player_one.height = player_height;

        player_two.width = player_width;
        player_two.height = player_height;

        physics.player_top_speed = player_top_speed;
        physics.player_accel = player_accel;
        physics.ball_accel = ball_accel;

        reset();
        if (requested_batch) {
            simulations.reserve(this->concurrent_sims);
            for (int i = 0; i < this->concurrent_sims; ++i)
                simulations.emplace_back(ball_radius, player_width, player_height, field_width, field_height, player_offset,
                    player_accel, player_top_speed, ball_accel, ball_vel, value, i, this->concurrent_sims, 0, 1);
        }
    };

    StepResult Game::step(Move player_one_move, Move player_two_move, float delta_time) {
        if (is_batch() && simulations.size() != 1) throw std::logic_error("Use step(actions, delta_time) for batched games");
        if (is_batch()) return simulations.front().step(player_one_move, player_two_move, delta_time);
        if (game_over) {
            reset();
        }

        move_player(player_one, p1_walls, player_one_move, delta_time);
        move_player(player_two, p2_walls, player_two_move, delta_time);
        return state(move_ball(delta_time));
    }

    Game::BatchResult Game::step(const std::vector<int>& actions, float delta_time) {
        if (!is_batch() || actions.size() != simulations.size() * 2 || !std::isfinite(delta_time) || delta_time < 0)
            throw std::invalid_argument("invalid batch actions or delta_time");
        for (int move : actions) if (move < -1 || move > 1) throw std::invalid_argument("moves must be -1, 0, or 1");
        BatchResult result;
        result.states.resize(simulations.size());
        std::vector<unsigned char> terminal(simulations.size());
        std::vector<StepResult> final_states(simulations.size());
        unsigned requested = num_threads > 0 ? static_cast<unsigned>(num_threads) : 1u;
        if (num_threads == 0 && simulations.size() >= 512) requested = 6;
        if (num_threads == 0 && simulations.size() >= 2048) requested = 8;
        if (num_threads == 0 && simulations.size() >= 4096) requested = 12;
        const unsigned workers = std::min<unsigned>(std::max(1u, requested), simulations.size());
        auto run = [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                auto& game = simulations[i];
                result.states[i] = game.step(static_cast<Move>(actions[2*i]), static_cast<Move>(actions[2*i+1]), delta_time);
                if (result.states[i].game_over) {
                    terminal[i] = 1;
                    final_states[i] = result.states[i];
                    result.states[i] = game.reset();
                }
            }
        };
        if (workers < 2) run(0, simulations.size());
        else {
            std::vector<std::future<void>> jobs;
            for (unsigned w = 1; w < workers; ++w) {
                const std::size_t begin = simulations.size() * w / workers;
                const std::size_t end = simulations.size() * (w + 1) / workers;
                jobs.push_back(worker_pool().submit([&, begin, end]{ run(begin, end); }));
            }
            run(0, simulations.size() / workers);
            for (auto& job : jobs) job.get();
        }
        for (std::size_t i = 0; i < terminal.size(); ++i) if (terminal[i]) {
            result.terminal_indices.push_back(static_cast<int>(i));
            result.terminal_states.push_back(final_states[i]);
        }
        return result;
    }

    StepResult Game::state(int ball_contact) const {
        return StepResult{
            ball.x,
            ball.y,
            ball.x_vel,
            ball.y_vel,
            player_one.x,
            player_one.y,
            player_one.y_vel,
            player_two.x,
            player_two.y,
            player_two.y_vel,
            ball_contact,
            winner,
            game_over
        };
    }

    StepResult Game::reset() {
        if (count > 1) {
            // Interleaved slots give each row its own angles across the serve range.
            const unsigned last = (serve_slots - 1 - row) / count;
            const unsigned slot = row + count * std::uniform_int_distribution<unsigned>(0, last)(random);
            const double angle = (slot + 0.5) * (std::atan2(199.0, 100.0) / serve_slots);
            ball.x_vel = static_cast<float>(ball.vel * std::cos(angle));
            ball.y_vel = static_cast<float>(ball.vel * std::sin(angle));
        } else {
            const float x = std::uniform_int_distribution<int>(100, 199)(random) / 200.0f;
            const float y = std::uniform_int_distribution<int>(0, 199)(random) / 200.0f;
            const float scale = ball.vel / std::sqrt(x * x + y * y);
            ball.x_vel = scale * x;
            ball.y_vel = scale * y;
        }
        const int quadrant = std::uniform_int_distribution<int>(0, 3)(random);
        if (quadrant & 1) {
            ball.x_vel = -ball.x_vel;
        }
        if (quadrant & 2) {
            ball.y_vel = -ball.y_vel;
        }
        ball.x = field.field_width / 2.0f;
        ball.y = field.field_height / 2.0f;

        player_one.x = field.player_offset;
        player_one.y = (field.field_height - player_one.height) / 2.0f;
        player_one.y_vel = 0;

        player_two.x = field.field_width - field.player_offset - player_two.width;
        player_two.y = (field.field_height - player_two.height) / 2.0f;
        player_two.y_vel = 0;
        winner = 0;
        game_over = false;

        field_walls.assign_box_walls(0, 0, field.field_width, field.field_height, false);
        p1_walls.assign_box_walls(player_one.x, player_one.y, player_one.width, player_one.height, false);
        p2_walls.assign_box_walls(player_two.x, player_two.y, player_two.width, player_two.height, false);
        return state(0);
    }

    int Game::move_ball(float delta_time) {
        const Wall* walls[] = {
            &field_walls.left_wall, &field_walls.right_wall, &field_walls.top_wall, &field_walls.bottom_wall,
            &p1_walls.left_wall, &p1_walls.right_wall, &p1_walls.top_wall, &p1_walls.bottom_wall,
            &p2_walls.left_wall, &p2_walls.right_wall, &p2_walls.top_wall, &p2_walls.bottom_wall
        };
        int contact = 0;
        auto assign_round_winner = [this](const Wall* wall) {
            if (wall == &field_walls.left_wall) {
                winner = 2;
                game_over = true;
                return;
            }

            if (wall == &field_walls.right_wall) {
                winner = 1;
                game_over = true;
            }
        };

        float remaining_time = delta_time;
        int collisions = 0;
        constexpr int max_collisions_per_step = 128;

        while (remaining_time > 0.0f && collisions < max_collisions_per_step) {
            const float old_ball_x = ball.x;
            const float old_ball_y = ball.y;
            const float next_ball_x = old_ball_x + ball.x_vel * remaining_time;
            const float next_ball_y = old_ball_y + ball.y_vel * remaining_time;

            const Wall* hit_wall = nullptr;
            bool hit_vertical = false;
            float collision_time = remaining_time;
            float target_position = 0.0f;

            unsigned hit_index = 0;
            for (unsigned index = 0; index < 12; ++index) {
                const auto* wall = walls[index];

                const float min_x = std::min(wall->x1, wall->x2);
                const float max_x = std::max(wall->x1, wall->x2);
                const float min_y = std::min(wall->y1, wall->y2);
                const float max_y = std::max(wall->y1, wall->y2);

                if (wall->orientation == WallOrientation::Vertical) {
                    if (ball.x_vel > 0.0f) {
                        float t_hit = (wall->x1 - ball.radius - old_ball_x) / ball.x_vel;
                        if (t_hit >= 0.0f && t_hit <= remaining_time + 1e-6f && t_hit < collision_time) {
                            const float y_at_hit = old_ball_y + ball.y_vel * t_hit;
                            if (y_at_hit + ball.radius >= min_y && y_at_hit - ball.radius <= max_y) {
                                collision_time = t_hit;
                                hit_wall = wall;
                                hit_index = index;
                                hit_vertical = true;
                                target_position = wall->x1 - ball.radius;
                            }
                        }
                    }
                    else if (ball.x_vel < 0.0f) {
                        float t_hit = (wall->x1 + ball.radius - old_ball_x) / ball.x_vel;
                        if (t_hit >= 0.0f && t_hit <= remaining_time + 1e-6f && t_hit < collision_time) {
                            const float y_at_hit = old_ball_y + ball.y_vel * t_hit;
                            if (y_at_hit + ball.radius >= min_y && y_at_hit - ball.radius <= max_y) {
                                collision_time = t_hit;
                                hit_wall = wall;
                                hit_index = index;
                                hit_vertical = true;
                                target_position = wall->x1 + ball.radius;
                            }
                        }
                    }
                }
                else {
                    if (ball.y_vel > 0.0f) {
                        float t_hit = (wall->y1 - ball.radius - old_ball_y) / ball.y_vel;
                        if (t_hit >= 0.0f && t_hit <= remaining_time + 1e-6f && t_hit < collision_time) {
                            const float x_at_hit = old_ball_x + ball.x_vel * t_hit;
                            if (x_at_hit + ball.radius >= min_x && x_at_hit - ball.radius <= max_x) {
                                collision_time = t_hit;
                                hit_wall = wall;
                                hit_index = index;
                                hit_vertical = false;
                                target_position = wall->y1 - ball.radius;
                            }
                        }
                    }
                    else if (ball.y_vel < 0.0f) {
                        float t_hit = (wall->y1 + ball.radius - old_ball_y) / ball.y_vel;
                        if (t_hit >= 0.0f && t_hit <= remaining_time + 1e-6f && t_hit < collision_time) {
                            const float x_at_hit = old_ball_x + ball.x_vel * t_hit;
                            if (x_at_hit + ball.radius >= min_x && x_at_hit - ball.radius <= max_x) {
                                collision_time = t_hit;
                                hit_wall = wall;
                                hit_index = index;
                                hit_vertical = false;
                                target_position = wall->y1 + ball.radius;
                            }
                        }
                    }
                }
            }

            if (hit_wall == nullptr) {
                ball.x = next_ball_x;
                ball.y = next_ball_y;
                return contact;
            }

            assign_round_winner(hit_wall);
            if (game_over) {
                return contact;
            }

            ball.x = old_ball_x + ball.x_vel * collision_time;
            ball.y = old_ball_y + ball.y_vel * collision_time;

            if (hit_vertical) {
                ball.x = target_position;
                ball.x_vel *= -1.0f;
                ball.x_vel *= physics.ball_accel;
            }
            else {
                ball.y = target_position;
                ball.y_vel *= -1.0f;
                ball.y_vel *= physics.ball_accel;
            }

            if (hit_index >= 4) {
                contact = hit_index < 8 ? 1 : 2;
            }
            constexpr float max_angle = std::numbers::pi_v<float> / 18.0f;
            const float angle = std::uniform_real_distribution<float>(-max_angle, max_angle)(random);
            const float cosine = std::cos(angle);
            float sine = std::sin(angle);
            const float normal = hit_vertical ? ball.x_vel : ball.y_vel;
            const float rotated_normal = hit_vertical
                ? ball.x_vel * cosine - ball.y_vel * sine
                : ball.x_vel * sine + ball.y_vel * cosine;
            if (rotated_normal == 0.0f || std::signbit(rotated_normal) != std::signbit(normal)) {
                sine = -sine;
            }
            const float rotated_x = ball.x_vel * cosine - ball.y_vel * sine;
            ball.y_vel = ball.x_vel * sine + ball.y_vel * cosine;
            ball.x_vel = rotated_x;

            ++collisions;
            const float previous_remaining_time = remaining_time;
            remaining_time -= collision_time;
            if (remaining_time <= 1e-6f || remaining_time >= previous_remaining_time) {
                return contact;
            }
        }
        return contact;
    }

    void Game::move_player(PlayerData &player,Box &walls, Move move, float delta_time) {
        player.y_vel += physics.player_accel * delta_time * static_cast<float>(move) * -1.0f; //-1 because the y-axis is inverted in the game
        player.y_vel *= physics.player_friction;
        player.y += player.y_vel * delta_time;

        const float min_y = 0.0f;
        const float max_y = static_cast<float>(field.field_height - player.height);

        if (player.y < min_y) {
            player.y = min_y;
            player.y_vel = 0;
        }
        else if (player.y > max_y) {
            player.y = max_y;
            player.y_vel = 0;
        }

        walls.assign_box_walls(player.x, player.y, player.width, player.height, false);
    }

    Batch::Batch(unsigned count, std::uint64_t seed) {
        if (!count || count > Game::serve_slots) throw std::invalid_argument("invalid concurrent_sims");
        games.reserve(count);
        for (unsigned row = 0; row < count; ++row)
            games.emplace_back(10, 10, 100, 640, 480, 80, 2000.0f, 500.0f, 1.05f, 170.0f, seed, row, count);
    }

    std::vector<StepResult> Batch::step(const std::vector<int>& actions, float delta_time) {
        if (actions.size() != games.size() * 2 || !std::isfinite(delta_time) || delta_time < 0)
            throw std::invalid_argument("actions must have shape (concurrent_sims, 2) and delta_time must be nonnegative");
        std::vector<StepResult> result;
        result.reserve(games.size());
        for (std::size_t i = 0; i < games.size(); ++i) {
            if (actions[2*i] < -1 || actions[2*i] > 1 || actions[2*i+1] < -1 || actions[2*i+1] > 1)
                throw std::invalid_argument("moves must be -1, 0, or 1");
        }
        for (std::size_t i = 0; i < games.size(); ++i)
            result.push_back(games[i].step(static_cast<Move>(actions[2*i]), static_cast<Move>(actions[2*i+1]), delta_time));
        return result;
    }
}
