#ifndef REFQL_EXPECTED_H
#define REFQL_EXPECTED_H

#include <concepts>
#include <exception>
#include <functional>
#include <initializer_list>
#include <memory>
#include <type_traits>
#include <utility>

namespace refql {

template<class T, class E> class expected;
template<class E> class unexpected;

struct unexpect_t { explicit unexpect_t() = default; };
inline constexpr unexpect_t unexpect{};

template<class E> class bad_expected_access;

template<>
class bad_expected_access<void> : public std::exception
{
protected:
    bad_expected_access() noexcept = default;
    bad_expected_access(const bad_expected_access&) noexcept = default;
    bad_expected_access& operator=(const bad_expected_access&) noexcept = default;
    ~bad_expected_access() override = default;

public:
    const char* what() const noexcept override { return "refql::expected has no value"; }
};

template<class E>
class bad_expected_access : public bad_expected_access<void>
{
    E error_;

public:
    explicit bad_expected_access(E e) : error_(std::move(e)) {}

    E& error() & noexcept { return error_; }
    const E& error() const& noexcept { return error_; }
    E&& error() && noexcept { return std::move(error_); }
    const E&& error() const&& noexcept { return std::move(error_); }
};

namespace expected_detail {

template<class T> inline constexpr bool is_expected = false;
template<class T, class E> inline constexpr bool is_expected<expected<T, E>> = true;
template<class T> inline constexpr bool is_unexpected = false;
template<class E> inline constexpr bool is_unexpected<unexpected<E>> = true;

template<class E>
concept valid_error = std::is_object_v<E> && !std::is_array_v<E>
    && std::same_as<E, std::remove_cv_t<E>> && !is_unexpected<E>;

struct empty {};
struct invoke_value {};
struct invoke_error {};

// Specializations may change the storage of a non-void expected without
// changing the public error type or the representation of unexpected<E>.
template<class E>
struct error_storage { using type = E; };

// Keep trivial payloads trivially destructible. The nontrivial storage
// owns the lifetime of the active member, including during unwinding.
template<class V, class E, bool = std::is_trivially_destructible_v<V> && std::is_trivially_destructible_v<E>>
struct storage
{
    union payload { V value; E error; } item;
    bool has;
};

template<class V, class E>
struct storage<V, E, false>
{
    union payload
    {
        V value;
        E error;
        constexpr ~payload() {}
    } item;
    bool has;

    constexpr ~storage()
    {
        if (has)
            std::destroy_at(std::addressof(item.value));
        else
            std::destroy_at(std::addressof(item.error));
    }
};

// Prefer a payload's own conversion from an entire expected when present.
// A bool payload must convert the stored value, never the engagement flag.
template<class T, class U>
inline constexpr bool converts_from_expected =
    std::is_constructible_v<T, U&> || std::is_constructible_v<T, const U&>
    || std::is_constructible_v<T, U> || std::is_constructible_v<T, const U>
    || std::is_convertible_v<U&, T> || std::is_convertible_v<const U&, T>
    || std::is_convertible_v<U, T> || std::is_convertible_v<const U, T>;

template<class T, class E, class Other>
concept convert_members = (std::same_as<std::remove_cv_t<T>, bool> || !converts_from_expected<T, Other>)
    && !converts_from_expected<unexpected<E>, Other>;

// The old member must be restored if constructing its replacement throws.
// Exactly one alternative remains alive on every exit.
template<class T>
class rollback
{
    T* target_;

public:
    T saved;
    constexpr explicit rollback(T& old) noexcept : target_(std::addressof(old)), saved(std::move(old))
    {
        static_assert(std::is_nothrow_move_constructible_v<T>);
        std::destroy_at(target_);
    }
    rollback(const rollback&) = delete;
    rollback& operator=(const rollback&) = delete;
    constexpr void commit() noexcept { target_ = nullptr; }
    constexpr ~rollback()
    {
        if (target_)
            std::construct_at(target_, std::move(saved));
    }
};

template<class New, class Old, class Arg>
constexpr void replace(New& dest, Old& old, Arg&& arg)
{
    if constexpr (std::is_nothrow_constructible_v<New, Arg>) {
        std::destroy_at(std::addressof(old));
        std::construct_at(std::addressof(dest), std::forward<Arg>(arg));
    } else if constexpr (std::is_nothrow_move_constructible_v<New>) {
        New next(std::forward<Arg>(arg));
        std::destroy_at(std::addressof(old));
        std::construct_at(std::addressof(dest), std::move(next));
    } else {
        rollback<Old> restore(old);
        std::construct_at(std::addressof(dest), std::forward<Arg>(arg));
        restore.commit();
    }
}

} // namespace expected_detail

template<class E>
class unexpected
{
    static_assert(expected_detail::valid_error<E>);
    E error_;

public:
    template<class G = E>
        requires (!std::same_as<std::remove_cvref_t<G>, unexpected>
                  && !std::same_as<std::remove_cvref_t<G>, std::in_place_t>
                  && std::is_constructible_v<E, G>)
    constexpr explicit unexpected(G&& e) noexcept(std::is_nothrow_constructible_v<E, G>)
        : error_(std::forward<G>(e)) {}

    template<class... Args> requires std::is_constructible_v<E, Args...>
    constexpr explicit unexpected(std::in_place_t, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<E, Args...>) : error_(std::forward<Args>(args)...) {}

    template<class U, class... Args> requires std::is_constructible_v<E, std::initializer_list<U>&, Args...>
    constexpr explicit unexpected(std::in_place_t, std::initializer_list<U> list, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<E, std::initializer_list<U>&, Args...>)
        : error_(list, std::forward<Args>(args)...) {}

    constexpr E& error() & noexcept { return error_; }
    constexpr const E& error() const& noexcept { return error_; }
    constexpr E&& error() && noexcept { return std::move(error_); }
    constexpr const E&& error() const&& noexcept { return std::move(error_); }

    constexpr void swap(unexpected& other) noexcept(std::is_nothrow_swappable_v<E>)
        requires std::is_swappable_v<E>
    {
        using std::swap;
        swap(error_, other.error_);
    }

    friend constexpr void swap(unexpected& a, unexpected& b) noexcept(noexcept(a.swap(b)))
        requires std::is_swappable_v<E>
    {
        a.swap(b);
    }

    template<class G>
    friend constexpr bool operator==(const unexpected& a, const unexpected<G>& b)
    {
        return a.error_ == b.error();
    }
};

template<class E> unexpected(E) -> unexpected<E>;

/// An owning value or error. The same representation crosses driver, callback
/// and reflection boundaries in all supported language modes.
template<class T, class E>
class expected
{
    template<class, class> friend class expected;
    static constexpr bool is_void = std::is_void_v<T>;
    using V = std::conditional_t<is_void, expected_detail::empty, T>;
    static_assert(expected_detail::valid_error<E>);
    static_assert(std::is_object_v<V> && !std::is_array_v<V>
                  && !expected_detail::is_unexpected<std::remove_cv_t<V>>
                  && !std::same_as<std::remove_cv_t<V>, std::in_place_t>
                  && !std::same_as<std::remove_cv_t<V>, unexpect_t>);

    using stored_error = std::conditional_t<is_void, E, typename expected_detail::error_storage<E>::type>;
    static constexpr bool indirect = !std::same_as<stored_error, E>;
    using storage = expected_detail::storage<V, stored_error>;
    storage data_;

    static constexpr bool can_switch = std::is_nothrow_move_constructible_v<V> || std::is_nothrow_move_constructible_v<E>;

    static constexpr bool can_swap = can_switch && std::is_swappable_v<V> && std::is_move_constructible_v<V>
        && std::is_swappable_v<E> && std::is_move_constructible_v<E>;

    constexpr void destroy() noexcept
    {
        if (data_.has)
            std::destroy_at(std::addressof(data_.item.value));
        else
            std::destroy_at(std::addressof(data_.item.error));
    }

    template<class Other>
    static constexpr stored_error construct_error(Other&& other)
    {
        if constexpr (indirect && std::same_as<stored_error, typename std::remove_cvref_t<Other>::stored_error>)
            return std::forward<Other>(other).data_.item.error;
        else
            return stored_error(std::forward<Other>(other).error());
    }

    template<class Other>
    static constexpr storage construct_from(Other&& other)
    {
        if (!other.has_value())
            return {{.error = construct_error(std::forward<Other>(other))}, false};
        if constexpr (is_void)
            return {{.value = V()}, true};
        else
            return {{.value = V(*std::forward<Other>(other))}, true};
    }

    template<class U>
    constexpr expected& assign_value(U&& value)
    {
        if (data_.has)
            data_.item.value = std::forward<U>(value);
        else {
            expected_detail::replace(data_.item.value, data_.item.error, std::forward<U>(value));
            data_.has = true;
        }
        return *this;
    }

    template<class G>
    constexpr expected& assign_error(G&& e)
    {
        if constexpr (indirect && !std::same_as<std::remove_cvref_t<G>, stored_error>) {
            return assign_error(stored_error(std::forward<G>(e)));
        } else if (data_.has) {
            expected_detail::replace(data_.item.error, data_.item.value, std::forward<G>(e));
            data_.has = false;
        } else {
            data_.item.error = std::forward<G>(e);
        }
        return *this;
    }

    // Construct transformed payloads directly, including immovable prvalues.
    template<class F>
    constexpr expected(expected_detail::invoke_value, F&& f) : data_{{.value = f()}, true} {}
    template<class F>
    constexpr expected(expected_detail::invoke_error, F&& f) : data_{{.error = stored_error(f())}, false} {}

public:
    using value_type = T;
    using error_type = E;
    using unexpected_type = unexpected<E>;
    template<class U> using rebind = expected<U, E>;

    constexpr expected() noexcept(std::is_nothrow_default_constructible_v<V>)
        requires std::is_default_constructible_v<V> : data_{{.value = V()}, true} {}

    constexpr expected(const expected&)
        requires (std::is_trivially_copy_constructible_v<V> && std::is_trivially_copy_constructible_v<E>) = default;
    constexpr expected(const expected& other)
        noexcept(std::is_nothrow_copy_constructible_v<V> && std::is_nothrow_copy_constructible_v<stored_error>)
        requires (std::is_copy_constructible_v<V> && std::is_copy_constructible_v<E>
                  && !(std::is_trivially_copy_constructible_v<V> && std::is_trivially_copy_constructible_v<E>))
        : data_(construct_from(other)) {}

    constexpr expected(expected&&)
        requires (std::is_trivially_move_constructible_v<V> && std::is_trivially_move_constructible_v<E>) = default;
    constexpr expected(expected&& other)
        noexcept(std::is_nothrow_move_constructible_v<V> && std::is_nothrow_move_constructible_v<E>)
        requires (std::is_move_constructible_v<V> && std::is_move_constructible_v<E>
                  && !(std::is_trivially_move_constructible_v<V> && std::is_trivially_move_constructible_v<E>))
        : data_(construct_from(std::move(other))) {}

    template<class U, class G>
        requires (!std::same_as<expected, expected<U, G>> && is_void == std::is_void_v<U>
                  && (is_void || std::is_constructible_v<T, std::add_lvalue_reference_t<const U>>)
                  && std::is_constructible_v<E, const G&> && expected_detail::convert_members<T, E, expected<U, G>>)
    constexpr explicit(!std::is_convertible_v<std::add_lvalue_reference_t<const U>, T> || !std::is_convertible_v<const G&, E>)
    expected(const expected<U, G>& other) : data_(construct_from(other)) {}

    template<class U, class G>
        requires (!std::same_as<expected, expected<U, G>> && is_void == std::is_void_v<U>
                  && (is_void || std::is_constructible_v<T, std::add_rvalue_reference_t<U>>)
                  && std::is_constructible_v<E, G> && expected_detail::convert_members<T, E, expected<U, G>>)
    constexpr explicit(!std::is_convertible_v<std::add_rvalue_reference_t<U>, T> || !std::is_convertible_v<G, E>)
    expected(expected<U, G>&& other) : data_(construct_from(std::move(other))) {}

    template<class U = T>
        requires (!is_void && !std::same_as<std::remove_cvref_t<U>, expected>
                  && !std::same_as<std::remove_cvref_t<U>, std::in_place_t>
                  && !expected_detail::is_unexpected<std::remove_cvref_t<U>>
                  && !(std::same_as<std::remove_cv_t<T>, bool> && expected_detail::is_expected<std::remove_cvref_t<U>>)
                  && std::is_constructible_v<T, U>)
    constexpr explicit(!std::is_convertible_v<U, T>) expected(U&& value)
        noexcept(std::is_nothrow_constructible_v<T, U>) : data_{{.value = V(std::forward<U>(value))}, true} {}

    template<class G> requires std::is_constructible_v<E, const G&>
    constexpr explicit(!std::is_convertible_v<const G&, E>) expected(const unexpected<G>& e)
        noexcept(std::is_nothrow_constructible_v<stored_error, const G&>)
        : data_{{.error = stored_error(e.error())}, false} {}
    template<class G> requires std::is_constructible_v<E, G>
    constexpr explicit(!std::is_convertible_v<G, E>) expected(unexpected<G>&& e)
        noexcept(std::is_nothrow_constructible_v<stored_error, G>)
        : data_{{.error = stored_error(std::move(e).error())}, false} {}

    template<class... Args> requires (std::is_constructible_v<V, Args...> && (!is_void || sizeof...(Args) == 0))
    constexpr explicit expected(std::in_place_t, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<V, Args...>) : data_{{.value = V(std::forward<Args>(args)...)}, true} {}

    template<class U, class... Args> requires std::is_constructible_v<T, std::initializer_list<U>&, Args...>
    constexpr explicit expected(std::in_place_t, std::initializer_list<U> list, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<T, std::initializer_list<U>&, Args...>)
        : data_{{.value = V(list, std::forward<Args>(args)...)}, true} {}

    template<class... Args> requires std::is_constructible_v<E, Args...>
    constexpr explicit expected(unexpect_t, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<stored_error, Args...>)
        : data_{{.error = stored_error(std::forward<Args>(args)...)}, false} {}

    template<class U, class... Args> requires std::is_constructible_v<E, std::initializer_list<U>&, Args...>
    constexpr explicit expected(unexpect_t, std::initializer_list<U> list, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<stored_error, std::initializer_list<U>&, Args...>)
        : data_{{.error = stored_error(list, std::forward<Args>(args)...)}, false} {}

    constexpr expected& operator=(const expected& other)
        requires (can_switch && std::is_copy_constructible_v<V> && std::is_copy_assignable_v<V>
                  && std::is_copy_constructible_v<E> && std::is_copy_assignable_v<E>)
    {
        if (this == std::addressof(other))
            return *this;
        return other.data_.has ? assign_value(other.data_.item.value) : assign_error(other.data_.item.error);
    }

    constexpr expected& operator=(expected&& other)
        noexcept(std::is_nothrow_move_constructible_v<V> && std::is_nothrow_move_assignable_v<V>
                 && std::is_nothrow_move_constructible_v<E> && std::is_nothrow_move_assignable_v<E>)
        requires (can_switch && std::is_move_constructible_v<V> && std::is_move_assignable_v<V>
                  && std::is_move_constructible_v<E> && std::is_move_assignable_v<E>)
    {
        if (this == std::addressof(other))
            return *this;
        return other.data_.has ? assign_value(std::move(other.data_.item.value)) : assign_error(std::move(other.data_.item.error));
    }

    template<class U = T>
        requires (!is_void && !std::same_as<std::remove_cvref_t<U>, expected>
                  && !expected_detail::is_unexpected<std::remove_cvref_t<U>>
                  && std::is_constructible_v<T, U> && std::is_assignable_v<V&, U>
                  && (can_switch || std::is_nothrow_constructible_v<T, U>))
    constexpr expected& operator=(U&& value) { return assign_value(std::forward<U>(value)); }

    template<class G>
        requires (std::is_constructible_v<E, const G&> && std::is_assignable_v<E&, const G&>
                  && (can_switch || std::is_nothrow_constructible_v<E, const G&>))
    constexpr expected& operator=(const unexpected<G>& e) { return assign_error(e.error()); }

    template<class G>
        requires (std::is_constructible_v<E, G> && std::is_assignable_v<E&, G>
                  && (can_switch || std::is_nothrow_constructible_v<E, G>))
    constexpr expected& operator=(unexpected<G>&& e) { return assign_error(std::move(e).error()); }

    template<class... Args> requires (!is_void && std::is_nothrow_constructible_v<T, Args...>)
    constexpr V& emplace(Args&&... args) noexcept
    {
        destroy();
        data_.has = true;
        return *std::construct_at(std::addressof(data_.item.value), std::forward<Args>(args)...);
    }

    template<class U, class... Args>
        requires std::is_nothrow_constructible_v<T, std::initializer_list<U>&, Args...>
    constexpr V& emplace(std::initializer_list<U> list, Args&&... args) noexcept
    {
        destroy();
        data_.has = true;
        return *std::construct_at(std::addressof(data_.item.value), list, std::forward<Args>(args)...);
    }

    constexpr void emplace() noexcept requires is_void
    {
        if (!data_.has) {
            destroy();
            std::construct_at(std::addressof(data_.item.value));
            data_.has = true;
        }
    }

    constexpr void swap(expected& other)
        noexcept(std::is_nothrow_swappable_v<V> && std::is_nothrow_move_constructible_v<V>
                 && std::is_nothrow_swappable_v<E> && std::is_nothrow_move_constructible_v<E>)
        requires can_swap
    {
        using std::swap;
        if (data_.has == other.data_.has) {
            if (data_.has)
                swap(data_.item.value, other.data_.item.value);
            else
                swap(data_.item.error, other.data_.item.error);
            return;
        }

        auto& success = data_.has ? data_ : other.data_;
        auto& failure = data_.has ? other.data_ : data_;
        if constexpr (std::is_nothrow_move_constructible_v<stored_error>) {
            expected_detail::rollback<stored_error> restore(failure.item.error);
            std::construct_at(std::addressof(failure.item.value), std::move(success.item.value));
            std::destroy_at(std::addressof(success.item.value));
            std::construct_at(std::addressof(success.item.error), std::move(restore.saved));
            restore.commit();
        } else {
            expected_detail::rollback<V> restore(success.item.value);
            std::construct_at(std::addressof(success.item.error), std::move(failure.item.error));
            std::destroy_at(std::addressof(failure.item.error));
            std::construct_at(std::addressof(failure.item.value), std::move(restore.saved));
            restore.commit();
        }
        success.has = false;
        failure.has = true;
    }

    friend constexpr void swap(expected& a, expected& b) noexcept(noexcept(a.swap(b)))
        requires can_swap
    {
        a.swap(b);
    }

    [[nodiscard]] constexpr bool has_value() const noexcept { return data_.has; }
    constexpr explicit operator bool() const noexcept { return data_.has; }

    constexpr T* operator->() noexcept requires (!is_void) { return std::addressof(data_.item.value); }
    constexpr const T* operator->() const noexcept requires (!is_void) { return std::addressof(data_.item.value); }
    constexpr V& operator*() & noexcept requires (!is_void) { return data_.item.value; }
    constexpr const V& operator*() const& noexcept requires (!is_void) { return data_.item.value; }
    constexpr V&& operator*() && noexcept requires (!is_void) { return std::move(data_.item.value); }
    constexpr const V&& operator*() const&& noexcept requires (!is_void) { return std::move(data_.item.value); }
    constexpr void operator*() const& noexcept requires is_void {}

    constexpr E& error() & noexcept(!indirect)
    {
        if constexpr (indirect)
            return data_.item.error.get();
        else
            return data_.item.error;
    }
    constexpr const E& error() const& noexcept
    {
        if constexpr (indirect)
            return data_.item.error.get();
        else
            return data_.item.error;
    }
    constexpr E&& error() && noexcept(!indirect) { return std::move(error()); }
    constexpr const E&& error() const&& noexcept { return std::move(error()); }

    constexpr std::add_lvalue_reference_t<T> value() &
    {
        if (!data_.has)
            throw bad_expected_access<E>(error());
        return **this;
    }
    constexpr std::add_lvalue_reference_t<const T> value() const&
    {
        if (!data_.has)
            throw bad_expected_access<E>(error());
        return **this;
    }
    constexpr std::add_rvalue_reference_t<T> value() &&
    {
        if (!data_.has)
            throw bad_expected_access<E>(std::move(*this).error());
        return *std::move(*this);
    }
    constexpr std::add_rvalue_reference_t<const T> value() const&&
    {
        if (!data_.has)
            throw bad_expected_access<E>(std::move(*this).error());
        return *std::move(*this);
    }

    template<class U = std::remove_cv_t<T>> requires (!is_void)
    constexpr T value_or(U&& fallback) const&
    {
        static_assert(std::is_copy_constructible_v<T> && std::is_convertible_v<U, T>);
        return data_.has ? data_.item.value : static_cast<T>(std::forward<U>(fallback));
    }
    template<class U = std::remove_cv_t<T>> requires (!is_void)
    constexpr T value_or(U&& fallback) &&
    {
        static_assert(std::is_move_constructible_v<T> && std::is_convertible_v<U, T>);
        return data_.has ? std::move(data_.item.value) : static_cast<T>(std::forward<U>(fallback));
    }

    template<class G = E>
    constexpr E error_or(G&& fallback) const&
    {
        static_assert(std::is_copy_constructible_v<E> && std::is_convertible_v<G, E>);
        return data_.has ? static_cast<E>(std::forward<G>(fallback)) : error();
    }
    template<class G = E>
    constexpr E error_or(G&& fallback) &&
    {
        static_assert(std::is_move_constructible_v<E> && std::is_convertible_v<G, E>);
        return data_.has ? static_cast<E>(std::forward<G>(fallback)) : std::move(*this).error();
    }

private:
    template<class Self, class F>
    static constexpr decltype(auto) invoke(Self&& self, F&& f)
    {
        if constexpr (is_void)
            return std::invoke(std::forward<F>(f));
        else
            return std::invoke(std::forward<F>(f), *std::forward<Self>(self));
    }

    template<class R, class Self>
    static constexpr R propagate(Self&& self)
    {
        // Transferring the stored diagnostic avoids allocating again when
        // a moved failure skips a callback and changes the value type.
        if constexpr (indirect && !R::is_void)
            return R(expected_detail::invoke_error{}, [&] {
                return construct_error(std::forward<Self>(self));
            });
        else
            return R(unexpect, std::forward<Self>(self).error());
    }

    template<class Self, class F>
    static constexpr auto and_then_impl(Self&& self, F&& f)
    {
        using R = std::remove_cvref_t<decltype(invoke(std::forward<Self>(self), std::forward<F>(f)))>;
        static_assert(expected_detail::is_expected<R> && std::same_as<typename R::error_type, E>);
        if (self.data_.has)
            return invoke(std::forward<Self>(self), std::forward<F>(f));
        return propagate<R>(std::forward<Self>(self));
    }

    template<class Self, class F>
    static constexpr auto or_else_impl(Self&& self, F&& f)
    {
        using R = std::remove_cvref_t<std::invoke_result_t<F, decltype(std::forward<Self>(self).error())>>;
        static_assert(expected_detail::is_expected<R> && std::same_as<typename R::value_type, T>);
        if (!self.data_.has)
            return std::invoke(std::forward<F>(f), std::forward<Self>(self).error());
        if constexpr (is_void)
            return R();
        else
            return R(std::in_place, *std::forward<Self>(self));
    }

    template<class Self, class F>
    static constexpr auto transform_impl(Self&& self, F&& f)
    {
        auto apply = [&]() -> decltype(auto) {
            return invoke(std::forward<Self>(self), std::forward<F>(f));
        };
        using U = std::remove_cv_t<decltype(apply())>;
        using R = expected<U, E>;
        if (!self.data_.has)
            return propagate<R>(std::forward<Self>(self));
        if constexpr (std::is_void_v<U>) {
            apply();
            return R();
        } else {
            return R(expected_detail::invoke_value{}, apply);
        }
    }

    template<class Self, class F>
    static constexpr auto transform_error_impl(Self&& self, F&& f)
    {
        auto apply = [&]() -> decltype(auto) {
            return std::invoke(std::forward<F>(f), std::forward<Self>(self).error());
        };
        using R = expected<T, std::remove_cv_t<decltype(apply())>>;
        if (!self.data_.has)
            return R(expected_detail::invoke_error{}, apply);
        if constexpr (is_void)
            return R();
        else
            return R(std::in_place, *std::forward<Self>(self));
    }

public:
    template<class F> requires std::is_constructible_v<E, E&>
    constexpr auto and_then(F&& f) &
    {
        return and_then_impl(*this, std::forward<F>(f));
    }
    template<class F> requires std::is_constructible_v<E, const E&>
    constexpr auto and_then(F&& f) const&
    {
        return and_then_impl(*this, std::forward<F>(f));
    }
    template<class F> requires std::is_constructible_v<E, E&&>
    constexpr auto and_then(F&& f) &&
    {
        return and_then_impl(std::move(*this), std::forward<F>(f));
    }
    template<class F> requires std::is_constructible_v<E, const E&&>
    constexpr auto and_then(F&& f) const&&
    {
        return and_then_impl(std::move(*this), std::forward<F>(f));
    }

    template<class F> requires (is_void || std::is_constructible_v<V, V&>)
    constexpr auto or_else(F&& f) &
    {
        return or_else_impl(*this, std::forward<F>(f));
    }
    template<class F> requires (is_void || std::is_constructible_v<V, const V&>)
    constexpr auto or_else(F&& f) const&
    {
        return or_else_impl(*this, std::forward<F>(f));
    }
    template<class F> requires (is_void || std::is_constructible_v<V, V&&>)
    constexpr auto or_else(F&& f) &&
    {
        return or_else_impl(std::move(*this), std::forward<F>(f));
    }
    template<class F> requires (is_void || std::is_constructible_v<V, const V&&>)
    constexpr auto or_else(F&& f) const&&
    {
        return or_else_impl(std::move(*this), std::forward<F>(f));
    }

    template<class F> requires std::is_constructible_v<E, E&>
    constexpr auto transform(F&& f) &
    {
        return transform_impl(*this, std::forward<F>(f));
    }
    template<class F> requires std::is_constructible_v<E, const E&>
    constexpr auto transform(F&& f) const&
    {
        return transform_impl(*this, std::forward<F>(f));
    }
    template<class F> requires std::is_constructible_v<E, E&&>
    constexpr auto transform(F&& f) &&
    {
        return transform_impl(std::move(*this), std::forward<F>(f));
    }
    template<class F> requires std::is_constructible_v<E, const E&&>
    constexpr auto transform(F&& f) const&&
    {
        return transform_impl(std::move(*this), std::forward<F>(f));
    }

    template<class F> requires (is_void || std::is_constructible_v<V, V&>)
    constexpr auto transform_error(F&& f) &
    {
        return transform_error_impl(*this, std::forward<F>(f));
    }
    template<class F> requires (is_void || std::is_constructible_v<V, const V&>)
    constexpr auto transform_error(F&& f) const&
    {
        return transform_error_impl(*this, std::forward<F>(f));
    }
    template<class F> requires (is_void || std::is_constructible_v<V, V&&>)
    constexpr auto transform_error(F&& f) &&
    {
        return transform_error_impl(std::move(*this), std::forward<F>(f));
    }
    template<class F> requires (is_void || std::is_constructible_v<V, const V&&>)
    constexpr auto transform_error(F&& f) const&&
    {
        return transform_error_impl(std::move(*this), std::forward<F>(f));
    }

    template<class U, class G> requires (is_void == std::is_void_v<U>)
    friend constexpr bool operator==(const expected& a, const expected<U, G>& b)
    {
        if (a.data_.has != b.has_value())
            return false;
        if (!a.data_.has)
            return a.error() == b.error();
        if constexpr (is_void)
            return true;
        else
            return a.data_.item.value == *b;
    }

    template<class U>
        requires (!is_void && !expected_detail::is_expected<U> && !expected_detail::is_unexpected<U>)
    friend constexpr bool operator==(const expected& a, const U& value)
    {
        return a.data_.has && a.data_.item.value == value;
    }

    template<class G>
    friend constexpr bool operator==(const expected& a, const unexpected<G>& e)
    {
        return !a.data_.has && a.error() == e.error();
    }
};

} // namespace refql

#endif // REFQL_EXPECTED_H
