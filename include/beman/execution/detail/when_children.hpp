// include/beman/execution/detail/when_children.hpp                 -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#ifndef INCLUDED_BEMAN_EXECUTION_DETAIL_WHEN_CHILDREN
#define INCLUDED_BEMAN_EXECUTION_DETAIL_WHEN_CHILDREN

#include <beman/execution/detail/common.hpp>
#ifdef BEMAN_HAS_IMPORT_STD
import std;
#else
#include <atomic>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#endif
#ifdef BEMAN_HAS_MODULES
import beman.execution.detail.default_impls;
import beman.execution.detail.env_of_t;
import beman.execution.detail.forward_like;
import beman.execution.detail.fwd_env;
import beman.execution.detail.get_env;
import beman.execution.detail.get_stop_token;
import beman.execution.detail.inplace_stop_source;
import beman.execution.detail.join_env;
import beman.execution.detail.nested_sender_has_affine;
import beman.execution.detail.on_stop_request;
import beman.execution.detail.prop;
import beman.execution.detail.sender;
import beman.execution.detail.stop_callback_for_t;
import beman.execution.detail.stop_token_of_t;
#else
#include <beman/execution/detail/default_impls.hpp>
#include <beman/execution/detail/env_of_t.hpp>
#include <beman/execution/detail/forward_like.hpp>
#include <beman/execution/detail/fwd_env.hpp>
#include <beman/execution/detail/get_env.hpp>
#include <beman/execution/detail/get_stop_token.hpp>
#include <beman/execution/detail/inplace_stop_source.hpp>
#include <beman/execution/detail/join_env.hpp>
#include <beman/execution/detail/nested_sender_has_affine.hpp>
#include <beman/execution/detail/on_stop_request.hpp>
#include <beman/execution/detail/prop.hpp>
#include <beman/execution/detail/sender.hpp>
#include <beman/execution/detail/stop_callback_for_t.hpp>
#include <beman/execution/detail/stop_token_of_t.hpp>
#endif

namespace beman::execution::detail {
inline constexpr auto make_when_children_env = [](const ::beman::execution::inplace_stop_source& stop_src,
                                                  auto&&                                         env) noexcept {
    return ::beman::execution::detail::join_env(
        ::beman::execution::prop{::beman::execution::get_stop_token, stop_src.get_token()},
        ::std::forward<decltype(env)>(env));
};

template <typename Env>
using when_children_env = decltype(make_when_children_env(::std::declval<::beman::execution::inplace_stop_source>(),
                                                          ::std::declval<fwd_env_t<Env>>()));

struct when_children_impls : default_impls {
    static constexpr auto get_env = [](auto, auto& state, const auto& receiver) noexcept {
        return make_when_children_env(state.stop_src, fwd_env(::beman::execution::get_env(receiver)));
    };
};

template <typename Tag>
struct when_children_affine {
    template <::beman::execution::sender Sender>
        requires nested_sender_has_affine<Sender>
    static auto affine(Sender&& sender) {
        return ::std::forward<Sender>(sender).apply([](auto&&, auto&&, auto&&... child) {
            return Tag{}(::beman::execution::detail::forward_like<Sender>(child).affine()...);
        });
    }
};

template <typename Receiver, typename State>
struct when_children_state {
    explicit when_children_state(::std::size_t children) noexcept : remaining(children) {}

    void register_stop_callback(Receiver& receiver) noexcept {
        this->receiver = ::std::addressof(receiver);
        this->on_stop.emplace(::beman::execution::get_stop_token(::beman::execution::get_env(receiver)),
                              on_stop_request{*this});
    }

    void reset_stop_callback() noexcept { this->on_stop.reset(); }

    void arrive(Receiver& receiver) noexcept {
        // The last arrival observes the results saved before the other arrivals.
        if (this->remaining.fetch_sub(1, ::std::memory_order_acq_rel) == 1)
            static_cast<State&>(*this).complete(receiver);
    }

    void request_stop() noexcept {
        // Hold an arrival while notifying the children. They can complete synchronously
        // inside request_stop(), and the receiver can destroy the state on completion.
        if (this->remaining.fetch_add(1, ::std::memory_order_relaxed) == 0) {
            this->remaining.fetch_sub(1, ::std::memory_order_relaxed);
            return;
        }
        this->stop_src.request_stop();
        this->arrive(*this->receiver);
    }

    ::beman::execution::inplace_stop_source stop_src;

  private:
    using stop_callback = ::beman::execution::stop_callback_for_t<
        ::beman::execution::stop_token_of_t<::beman::execution::env_of_t<Receiver>>,
        on_stop_request<when_children_state>>;

    ::std::atomic<::std::size_t>   remaining;
    Receiver*                      receiver{};
    ::std::optional<stop_callback> on_stop;
};
} // namespace beman::execution::detail

#endif // INCLUDED_BEMAN_EXECUTION_DETAIL_WHEN_CHILDREN
