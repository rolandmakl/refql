#ifndef REFQL_RESULT_SET_H
#define REFQL_RESULT_SET_H

#include <cassert>
#include <cstddef>
#include <iterator>
#include <optional>
#include <type_traits>
#include <utility>

#include <refql/error.hpp>
#include <refql/refql.hpp>

namespace refql {

// The backend cursor owns its resources through RAII. Explicit close and
// normal exhaustion also report cleanup errors through close_cursor().
/// Move-only single-pass cursor. Iteration and next() share the same position.
template<class Row, class Cursor, class Decoder>
class result_set
{
public:
    using row_type = Row;

    REFQL_COPY_PROTECTOR(result_set);

    result_set(Cursor cursor, Decoder decoder)
        : cursor_(std::move(cursor)), decoder_(std::move(decoder))
    {}

    result_set(result_set&& other) noexcept(std::is_nothrow_move_constructible_v<Cursor>
                                         && std::is_nothrow_move_constructible_v<Decoder>)
        : cursor_(std::move(other.cursor_)), decoder_(std::move(other.decoder_))
    {
        other.cursor_.reset();
        other.invalidate();
    }

    result_set& operator=(result_set&& other)
    {
        if (this != &other) {
            invalidate();
            decoder_ = std::move(other.decoder_);
            if (other.cursor_)
                cursor_.emplace(std::move(*other.cursor_));
            else
                cursor_.reset();
            other.cursor_.reset();
            other.invalidate();
        }
        return *this;
    }

    /// Release the cursor and invalidate iterators. PostgreSQL may block while draining unread results.
    [[nodiscard]] result<void> close()
    {
        invalidate();
        return finish();
    }

    /// Advance to an owning row. Exhaustion returns an empty optional. Errors close the cursor.
    [[nodiscard]] result<std::optional<Row>> next()
    {
        invalidate();
        if (!cursor_)
            return std::nullopt;

        auto raw = next_row(*cursor_);
        if (!raw) {
            (void)finish(); // Preserve the original step error.
            return refql::unexpected(std::move(raw.error()));
        }
        if (!*raw) {
            if (auto status = finish(); !status)
                return refql::unexpected(std::move(status.error()));
            return std::nullopt;
        }
        auto decoded = decoder_.decode(**raw);
        if (!decoded) {
            (void)finish();
            return refql::unexpected(std::move(decoded.error()));
        }
        // A selected NULL scalar is an engaged row holding an empty optional.
        return std::optional<Row>{std::in_place, std::move(*decoded)};
    }

    class iterator
    {
    public:
        using iterator_concept = std::input_iterator_tag;
        using value_type = result<Row>;
        using difference_type = std::ptrdiff_t;

        explicit iterator(result_set& owner) : owner_(&owner), generation_(owner.generation_) {}

        value_type& operator*() const
        {
            assert(*this != std::default_sentinel);
            return *owner_->current_;
        }

        iterator& operator++()
        {
            if (*this != std::default_sentinel) {
                owner_->advance();
                generation_ = owner_->generation_;
            }
            return *this;
        }

        void operator++(int) { ++*this; }

        bool operator==(std::default_sentinel_t) const noexcept
        {
            return generation_ != owner_->generation_ || !owner_->current_;
        }

    private:
        result_set* owner_;
        std::size_t generation_;
    };

    [[nodiscard]] iterator begin() &
    {
        advance();
        return iterator(*this);
    }

    [[nodiscard]] std::default_sentinel_t end() const noexcept { return {}; }

private:
    std::optional<Cursor> cursor_;
    [[no_unique_address]] Decoder decoder_;
    std::optional<result<Row>> current_;
    std::size_t generation_ = 0;

    result<void> finish()
    {
        if (!cursor_)
            return {};
        auto status = close_cursor(*cursor_);
        cursor_.reset();
        return status;
    }

    void invalidate() noexcept
    {
        current_.reset();
        ++generation_;
    }

    void advance()
    {
        auto item = next();
        if (!item)
            current_.emplace(refql::unexpected(std::move(item.error())));
        else if (*item)
            current_.emplace(std::in_place, std::move(**item));
    }
};

} // namespace refql

#endif // REFQL_RESULT_SET_H
