// include/beman/execution/detail/when_any.hpp                      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#ifndef INCLUDED_BEMAN_EXECUTION_DETAIL_WHEN_ANY
#define INCLUDED_BEMAN_EXECUTION_DETAIL_WHEN_ANY

#include <beman/execution/detail/common.hpp>
#ifdef BEMAN_HAS_IMPORT_STD
import std;
#else
#include <atomic>
#include <concepts>
#include <cstddef>
#include <exception>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#endif
#ifdef BEMAN_HAS_MODULES
import beman.execution.detail.as_tuple;
import beman.execution.detail.basic_sender;
import beman.execution.detail.common_domain;
import beman.execution.detail.compl_domain;
import beman.execution.detail.completion_signatures;
import beman.execution.detail.completion_signatures_of_t;
import beman.execution.detail.env;
import beman.execution.detail.env_of_t;
import beman.execution.detail.forward_like;
import beman.execution.detail.get_completion_domain;
import beman.execution.detail.get_completion_scheduler;
import beman.execution.detail.get_env;
import beman.execution.detail.get_stop_token;
import beman.execution.detail.hide_completion_queries;
import beman.execution.detail.is_decay_copyable_sigs;
import beman.execution.detail.make_sender;
import beman.execution.detail.meta.combine;
import beman.execution.detail.meta.to;
import beman.execution.detail.meta.transform;
import beman.execution.detail.meta.unique;
import beman.execution.detail.sender;
import beman.execution.detail.set_error;
import beman.execution.detail.set_stopped;
import beman.execution.detail.set_value;
import beman.execution.detail.start;
import beman.execution.detail.type_list;
import beman.execution.detail.unreachable;
import beman.execution.detail.when_children;
#else
#include <beman/execution/detail/as_tuple.hpp>
#include <beman/execution/detail/basic_sender.hpp>
#include <beman/execution/detail/common_domain.hpp>
#include <beman/execution/detail/compl_domain.hpp>
#include <beman/execution/detail/completion_signatures.hpp>
#include <beman/execution/detail/completion_signatures_of_t.hpp>
#include <beman/execution/detail/env.hpp>
#include <beman/execution/detail/env_of_t.hpp>
#include <beman/execution/detail/forward_like.hpp>
#include <beman/execution/detail/get_completion_domain.hpp>
#include <beman/execution/detail/get_completion_scheduler.hpp>
#include <beman/execution/detail/get_env.hpp>
#include <beman/execution/detail/get_stop_token.hpp>
#include <beman/execution/detail/hide_completion_queries.hpp>
#include <beman/execution/detail/is_decay_copyable_sigs.hpp>
#include <beman/execution/detail/make_sender.hpp>
#include <beman/execution/detail/meta_combine.hpp>
#include <beman/execution/detail/meta_to.hpp>
#include <beman/execution/detail/meta_transform.hpp>
#include <beman/execution/detail/meta_unique.hpp>
#include <beman/execution/detail/sender.hpp>
#include <beman/execution/detail/set_error.hpp>
#include <beman/execution/detail/set_stopped.hpp>
#include <beman/execution/detail/set_value.hpp>
#include <beman/execution/detail/start.hpp>
#include <beman/execution/detail/type_list.hpp>
#include <beman/execution/detail/unreachable.hpp>
#include <beman/execution/detail/when_children.hpp>
#endif

// ----------------------------------------------------------------------------

namespace beman::execution::detail {
template <typename Env>
using when_any_env = when_children_env<Env>;

struct when_any_t : when_children_affine<when_any_t> {
    template <::beman::execution::sender... Sender>
        requires(sizeof...(Sender) > 0)
    auto operator()(Sender&&... sender) const
        noexcept((... && ::std::is_nothrow_constructible_v<::std::remove_cvref_t<Sender>, Sender>)) {
        return ::beman::execution::detail::make_sender(*this, {}, ::std::forward<Sender>(sender)...);
    }

  private:
    template <typename Sig>
    struct decay_signature;
    template <typename Tag, typename... Args>
    struct decay_signature<Tag(Args...)> {
        using type = Tag(::std::decay_t<Args>...);
    };

    template <typename Sig>
    using decay_signature_t = typename decay_signature<Sig>::type;

    template <typename Sender, typename Child, typename Env>
    using child_signatures =
        ::beman::execution::completion_signatures_of_t<decltype(::beman::execution::detail::forward_like<Sender>(
                                                           ::std::declval<Child&>())),
                                                       when_any_env<Env>>;

    template <typename Sender, typename Env, typename = ::std::remove_cvref_t<Sender>>
    struct signatures;

    template <typename Sender, typename Env, typename Data, typename... Children>
        requires(... && requires { typename child_signatures<Sender, Children, Env>; }) &&
                (... && is_decay_copyable_sigs_v<child_signatures<Sender, Children, Env>>)
    struct signatures<Sender, Env, basic_sender<when_any_t, Data, Children...>> {
        using child_sigs = meta::combine<child_signatures<Sender, Children, Env>...>;
        using copy_error = ::std::conditional_t<
            is_nothrow_decay_copyable_sigs_v<child_sigs>,
            ::beman::execution::completion_signatures<>,
            ::beman::execution::completion_signatures<::beman::execution::set_error_t(::std::exception_ptr)>>;
        using type =
            meta::unique<meta::combine<meta::transform<decay_signature_t, child_sigs>,
                                       ::beman::execution::completion_signatures<::beman::execution::set_stopped_t()>,
                                       copy_error>>;
    };

    template <typename... Children>
    struct attrs {
        template <typename Tag, typename... Env>
        using child_domains = common_domain_t<compl_domain_of_t<Tag, Children, Env...>...>;

        // The last child to finish delivers the saved result, regardless of its own completion tag.
        template <typename Tag, typename... Env>
            requires(!::std::same_as<Tag, ::beman::execution::set_stopped_t>)
        static auto query(::beman::execution::get_completion_domain_t<Tag>, const Env&...) noexcept
            -> common_domain_t<child_domains<::beman::execution::set_value_t, Env...>,
                               child_domains<::beman::execution::set_error_t, Env...>,
                               child_domains<::beman::execution::set_stopped_t, Env...>> {
            return {};
        }
    };

    template <typename Child>
    struct single_child_attrs : attrs<Child>, hide_completion_queries<::beman::execution::env_of_t<Child>> {
        using base = hide_completion_queries<::beman::execution::env_of_t<Child>>;
        using attrs<Child>::query;
        using base::query;

        template <typename... Env>
            requires requires(const base& self, const Env&... env) {
                ::beman::execution::get_completion_scheduler<::beman::execution::set_value_t>(self.child_attrs,
                                                                                              env...);
            }
        auto query(::beman::execution::get_completion_scheduler_t<::beman::execution::set_value_t> get_scheduler,
                   const Env&... env) const noexcept {
            return get_scheduler(this->child_attrs, env...);
        }
    };

  public:
    template <typename Sender, typename Env = ::beman::execution::env<>>
        requires requires { typename signatures<Sender, Env>::type; }
    static consteval auto get_completion_signatures() noexcept {
        return typename signatures<Sender, Env>::type{};
    }

    struct impls_for : when_children_impls {
        struct get_attrs_impl {
            template <typename Child>
            auto operator()(const auto&, const Child& child) const noexcept {
                return single_child_attrs<Child>{{}, {::beman::execution::get_env(child)}};
            }

            template <typename... Children>
            auto operator()(const auto&, const Children&...) const noexcept {
                return attrs<Children...>{};
            }
        };
        static constexpr auto get_attrs = get_attrs_impl{};

        template <typename Receiver, typename Signatures>
        struct state_type : when_children_state<Receiver, state_type<Receiver, Signatures>> {
            using base        = when_children_state<Receiver, state_type>;
            using result_type = meta::to<::std::variant, meta::transform<as_tuple_t, meta::to<type_list, Signatures>>>;

            explicit state_type(::std::size_t children) noexcept : base(children) {}

            template <typename Tag, typename... Args>
            void save(Tag tag, Args&&... args) noexcept {
                // Exactly one child stores a result and requests stop before it arrives.
                bool expected = false;
                if (!this->claimed.compare_exchange_strong(expected, true, ::std::memory_order_relaxed))
                    return;

                BEMAN_EXECUTION_TRY {
                    this->result.template emplace<as_tuple_t<Tag(Args...)>>(tag, ::std::forward<Args>(args)...);
                }
                BEMAN_EXECUTION_CATCH(...) {
                    if constexpr (!is_nothrow_decay_copyable_sig_v<Tag(Args...)>) {
                        this->result
                            .template emplace<::std::tuple<::beman::execution::set_error_t, ::std::exception_ptr>>(
                                ::beman::execution::set_error, ::std::current_exception());
                    } else {
                        ::beman::execution::detail::unreachable();
                    }
                }
                this->stop_src.request_stop();
            }

            void complete(Receiver& receiver) noexcept {
                this->reset_stop_callback();
                if (::beman::execution::get_stop_token(::beman::execution::get_env(receiver)).stop_requested()) {
                    ::beman::execution::set_stopped(::std::move(receiver));
                } else {
                    ::std::visit(
                        [&](auto&& completion) noexcept {
                            ::std::apply(
                                [&](auto tag, auto&&... args) noexcept {
                                    tag(::std::move(receiver), ::std::forward<decltype(args)>(args)...);
                                },
                                ::std::move(completion));
                        },
                        ::std::move(this->result));
                }
            }

          private:
            ::std::atomic<bool> claimed{false};
            result_type         result{::std::in_place_type<::std::tuple<::beman::execution::set_stopped_t>>};
        };

        static constexpr auto get_state = []<typename Sender, typename Receiver>(Sender&&, Receiver&) noexcept
            requires requires { typename signatures<Sender, ::beman::execution::env_of_t<Receiver>>::type; }
        {
            using sigs = typename signatures<Sender, ::beman::execution::env_of_t<Receiver>>::type;
            return state_type<Receiver, sigs>{::std::remove_cvref_t<Sender>::size() - 2};
        };

        static constexpr auto start = [](auto& state, auto& receiver, auto&... ops) noexcept {
            state.register_stop_callback(receiver);
            if (state.stop_src.stop_requested()) {
                state.reset_stop_callback();
                ::beman::execution::set_stopped(::std::move(receiver));
            } else {
                (::beman::execution::start(ops), ...);
            }
        };

        static constexpr auto complete = [](auto, auto& state, auto& receiver, auto tag, auto&&... args) noexcept {
            state.save(tag, ::std::forward<decltype(args)>(args)...);
            state.arrive(receiver);
        };
    };
};
} // namespace beman::execution::detail

namespace beman::execution {
using when_any_t = ::beman::execution::detail::when_any_t;
inline constexpr ::beman::execution::when_any_t when_any{};
} // namespace beman::execution

// ----------------------------------------------------------------------------

#endif // INCLUDED_BEMAN_EXECUTION_DETAIL_WHEN_ANY
