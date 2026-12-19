// tests/beman/execution/exec-when-any.test.cpp                     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <test/execution.hpp>
#ifdef BEMAN_HAS_IMPORT_STD
import std;
#else
#include <barrier>
#include <concepts>
#include <exception>
#include <initializer_list>
#include <memory>
#include <thread>
#include <tuple>
#include <utility>
#endif
#ifdef BEMAN_HAS_MODULES
import beman.execution;
#else
#include <beman/execution/execution.hpp>
#endif

namespace {
template <typename Cpo>
concept accepts_no_children = requires(Cpo cpo) { cpo(); };

template <typename... Sigs>
struct signature_sender {
    using sender_concept = test_std::sender_tag;

    template <typename...>
    static consteval auto get_completion_signatures() noexcept -> test_std::completion_signatures<Sigs...> {
        return {};
    }
};

struct inline_domain {};

struct domain_sender : signature_sender<test_std::set_value_t(int)> {
    struct attrs {
        auto query(test_std::get_completion_domain_t<test_std::set_value_t>) const noexcept -> inline_domain {
            return {};
        }
    };

    auto get_env() const noexcept -> attrs { return {}; }
};

enum class signal { pending, value, error, stopped };

struct result {
    signal completion{signal::pending};
    int    value{};
};

struct stop_env {
    test_std::inplace_stop_token token;

    explicit stop_env(test_std::inplace_stop_token token) noexcept : token(token) {}
    stop_env(stop_env&&) noexcept = default;

    auto query(test_std::get_stop_token_t) const noexcept { return token; }
};

struct receiver {
    using receiver_concept = test_std::receiver_tag;
    result&                      output;
    test_std::inplace_stop_token token{};

    auto get_env() const noexcept { return stop_env{token}; }
    void set_value(int value) && noexcept { finish(signal::value, value); }
    void set_error(int value) && noexcept { finish(signal::error, value); }
    void set_stopped() && noexcept { finish(signal::stopped, 0); }

  private:
    void finish(signal completion, int value) noexcept {
        ASSERT(output.completion == signal::pending);
        output = {completion, value};
    }
};

struct pending_completion {
    void* state{};
    void (*finish)(void*, int) noexcept {};
    test_std::inplace_stop_token token{};

    void set_value(int value) const noexcept { finish(state, value); }
};

struct pending_sender : signature_sender<test_std::set_value_t(int)> {
    pending_completion& child;

    template <typename Receiver>
    auto connect(Receiver rcvr) const noexcept {
        struct operation {
            using operation_state_concept = test_std::operation_state_tag;
            pending_completion& child;
            Receiver            rcvr;

            void start() & noexcept {
                child = {this,
                         [](void* self, int value) noexcept {
                             test_std::set_value(std::move(static_cast<operation*>(self)->rcvr), value);
                         },
                         test_std::get_stop_token(test_std::get_env(rcvr))};
            }
        };
        return operation{child, std::move(rcvr)};
    }
};

void test_signatures() {
    static_assert(!accepts_no_children<test_std::when_any_t>);
    using multi = signature_sender<test_std::set_value_t(int&), test_std::set_value_t(double)>;
    auto sndr   = test_std::when_any(multi{}, test_std::just(1), test_std::just_error(2));
    using sigs  = test_std::completion_signatures_of_t<decltype(sndr)>;
    static_assert(std::same_as<sigs,
                               test_std::completion_signatures<test_std::set_value_t(int),
                                                               test_std::set_value_t(double),
                                                               test_std::set_error_t(int),
                                                               test_std::set_stopped_t()>>);

    using uncopyable = signature_sender<test_std::set_value_t(std::unique_ptr<int>&)>;
    static_assert(!test_std::sender_in<decltype(test_std::when_any(uncopyable{})), test_std::env<>>);
}

void test_attributes() {
    auto same_domain = test_std::when_any(domain_sender{}, domain_sender{});
    static_assert(std::same_as<decltype(test_std::get_completion_domain<test_std::set_value_t>(
                                   test_std::get_env(same_domain), test_std::env<>{})),
                               inline_domain>);

    test_std::run_loop loop;
    auto               scheduler = loop.get_scheduler();
    auto               scheduled = test_std::when_any(test_std::schedule(scheduler));
    ASSERT(test_std::get_completion_scheduler<test_std::set_value_t>(test_std::get_env(scheduled)) == scheduler);
}

void test_stop_and_wait() {
    for (const bool cancel : {false, true}) {
        test_std::inplace_stop_source source;
        pending_completion            first, second;
        result                        output;
        auto op = test_std::connect(test_std::when_any(pending_sender{{}, first}, pending_sender{{}, second}),
                                    receiver{output, source.get_token()});
        test_std::start(op);

        second.set_value(42);
        ASSERT(first.token.stop_requested());
        ASSERT(output.completion == signal::pending);
        if (cancel)
            source.request_stop();
        first.set_value(17);
        ASSERT(output.completion == (cancel ? signal::stopped : signal::value));
        ASSERT(cancel || output.value == 42);
    }

    test_std::inplace_stop_source source;
    source.request_stop();
    pending_completion child;
    result             output;
    auto op = test_std::connect(test_std::when_any(pending_sender{{}, child}), receiver{output, source.get_token()});
    test_std::start(op);
    ASSERT(output.completion == signal::stopped);
    ASSERT(child.state == nullptr);
}

void test_concurrent_completions() {
    test_std::inplace_stop_source source;
    pending_completion            first, second;
    result                        output;
    auto op = test_std::connect(test_std::when_any(pending_sender{{}, first}, pending_sender{{}, second}),
                                receiver{output, source.get_token()});
    test_std::start(op);

    std::barrier gate{3};
    std::thread  first_thread([&] {
        gate.arrive_and_wait();
        first.set_value(1);
    });
    std::thread  second_thread([&] {
        gate.arrive_and_wait();
        second.set_value(2);
    });
    gate.arrive_and_wait();
    source.request_stop();
    first_thread.join();
    second_thread.join();

    ASSERT(output.completion == signal::stopped ||
           (output.completion == signal::value && (output.value == 1 || output.value == 2)));
}

void test_completion_inside_stop_callback() {
    test_std::inplace_stop_source source;
    pending_completion            child;
    result                        output;
    auto op = test_std::connect(test_std::when_any(pending_sender{{}, child}), receiver{output, source.get_token()});
    test_std::start(op);

    test_std::inplace_stop_callback callback(child.token, [&]() noexcept {
        child.set_value(42);
        ASSERT(output.completion == signal::pending);
    });
    source.request_stop();
    ASSERT(output.completion == signal::stopped);
}

#ifdef __cpp_exceptions
struct throwing_copy {
    throwing_copy() = default;
    throwing_copy(const throwing_copy&) { throw 42; }
};

void test_throwing_decay_copy() {
    throwing_copy value;
    auto          child = test_std::just() | test_std::then([&]() noexcept -> throwing_copy& { return value; });
    auto          sndr  = test_std::when_any(std::move(child));
    using sigs          = test_std::completion_signatures_of_t<decltype(sndr)>;
    static_assert(sigs::count_of(test_std::set_error) == 1);
    try {
        test_std::sync_wait(std::move(sndr));
        ASSERT_UNREACHABLE();
    } catch (int error) {
        ASSERT(error == 42);
    }
}
#endif
} // namespace

TEST(exec_when_any) {
    test_signatures();
    test_attributes();
    test_stop_and_wait();
    test_concurrent_completions();
    test_completion_inside_stop_callback();

    {
        result output;
        auto   op =
            test_std::connect(test_std::when_any(test_std::just_error(17), test_std::just(42)), receiver{output});
        test_std::start(op);
        ASSERT(output.completion == signal::error && output.value == 17);
    }
    {
        auto value = test_std::sync_wait(test_std::when_any(test_std::just_stopped(), test_std::just(42)));
        ASSERT(!value);
    }
    {
        auto value = test_std::sync_wait(test_std::when_any(test_std::just(std::make_unique<int>(42))));
        ASSERT(value && *std::get<0>(*value) == 42);
    }
#ifdef __cpp_exceptions
    test_throwing_decay_copy();
#endif
}
