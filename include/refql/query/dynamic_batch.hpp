#ifndef REFQL_DYNAMIC_BATCH_H
#define REFQL_DYNAMIC_BATCH_H

#include <algorithm>
#include <array>
#include <iterator>
#include <span>
#include <vector>

#include <refql/query/dynamic_projection.hpp>

namespace refql {

namespace detail {
template<class T, class Scope> struct batch_collector;
}

template<reflected_record T, class Scope = detail::single_scope<T, detail::unqualified>>
class dynamic_batch;

/// Read-only slice of a named dynamic_batch. Moving or destroying the batch invalidates it.
template<reflected_record T, class Scope = detail::single_scope<T, detail::unqualified>>
class dynamic_row_view : public detail::dynamic_access<T, Scope>
{
public:
    using value_type = detail::row_variant<Scope>;

    [[nodiscard]] std::size_t size() const noexcept { return values_.size(); }
    [[nodiscard]] std::span<const value_type> values() const noexcept { return values_; }

    /// Copy the selected values into an independently owning row.
    [[nodiscard]] dynamic_row<T, Scope> own() const requires std::copy_constructible<value_type>
    {
        dynamic_row<T, Scope> row;
        row.values_ = std::vector<value_type>(values_.begin(), values_.end());
        return row;
    }

private:
    friend class dynamic_batch<T, Scope>;
    friend struct detail::dynamic_access<T, Scope>;
    std::span<const value_type> values_;
    std::span<const std::size_t> positions_;

    dynamic_row_view(std::span<const value_type> values, std::span<const std::size_t> positions)
        : values_(values), positions_(positions) {}

    // The batch's inverse map already gives the exact position for this selection.
    const value_type* find(std::size_t index, std::size_t) const noexcept
    {
        auto position = positions_[index];
        return position == std::variant_npos ? nullptr : &values_[position];
    }
};

/// Owns the decoded values and the field layout independently of the query and database.
template<reflected_record T, class Scope>
class dynamic_batch
{
public:
    using value_type = dynamic_row_view<T, Scope>;

    dynamic_batch(dynamic_batch&&) noexcept = default;
    dynamic_batch& operator=(dynamic_batch&&) noexcept = default;
    dynamic_batch(const dynamic_batch&) = delete;
    dynamic_batch& operator=(const dynamic_batch&) = delete;

    [[nodiscard]] bool empty() const noexcept { return blocks_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept
    {
        return empty() ? 0 : (blocks_.size() - 1) * block_rows_ + blocks_.back().size() / width_;
    }

    /// Requires index < size(). Each row is contiguous even across block boundaries.
    [[nodiscard]] value_type operator[](std::size_t index) const & noexcept
    {
        const auto& block = blocks_[index / block_rows_];
        return {std::span(block).subspan((index % block_rows_) * width_, width_), positions_};
    }
    value_type operator[](std::size_t) const && = delete;

    class iterator
    {
    public:
        using iterator_concept = std::forward_iterator_tag;
        using difference_type = std::ptrdiff_t;
        using value_type = dynamic_row_view<T, Scope>;

        iterator() = default;
        value_type operator*() const noexcept { return (*batch_)[index_]; }
        iterator& operator++() noexcept { ++index_; return *this; }
        iterator operator++(int) noexcept { auto old = *this; ++*this; return old; }
        bool operator==(const iterator&) const = default;

    private:
        friend class dynamic_batch;
        const dynamic_batch* batch_ = nullptr;
        std::size_t index_ = 0;
        iterator(const dynamic_batch* batch, std::size_t index) : batch_(batch), index_(index) {}
    };

    [[nodiscard]] iterator begin() const & noexcept { return {this, 0}; }
    [[nodiscard]] iterator end() const & noexcept { return {this, size()}; }
    iterator begin() const && = delete;
    iterator end() const && = delete;

private:
    friend struct detail::batch_collector<T, Scope>;
    using block = std::vector<detail::row_variant<Scope>>;
    std::vector<block> blocks_;
    std::array<std::size_t, Scope::columns.size()> positions_;
    std::size_t width_;
    std::size_t block_rows_;

    explicit dynamic_batch(std::span<const projection_term> fields) : width_(fields.size())
    {
        positions_.fill(std::variant_npos);
        for (std::size_t i = 0; i < width_; ++i)
            positions_[Scope::position_of(fields[i].column)] = i;
        // Stepping readers allocate at most 16 KiB of variants per block, or one wide row.
        constexpr auto slots = 16 * 1024 / sizeof(detail::row_variant<Scope>);
        block_rows_ = std::clamp<std::size_t>(slots / width_, 1, 256);
    }
};

namespace detail {

// The SELECT request borrows this collector only until execute_select returns.
template<class T, class Scope>
struct batch_collector
{
    using batch_type = dynamic_batch<T, Scope>;
    batch_type rows;
    std::size_t initial_rows;

    explicit batch_collector(std::span<const projection_term> fields)
        : rows(fields), initial_rows(std::min<std::size_t>(8, rows.block_rows_)) {}

    // A buffered backend can announce its exact count. Ignore unusable or late hints.
    void reserve(std::size_t count)
    {
        if (count && rows.empty() && count <= typename batch_type::block{}.max_size() / rows.width_)
            rows.block_rows_ = initial_rows = count;
    }

    result<void> append(const auto& row, std::span<const projection_term> fields)
    {
        auto& blocks = rows.blocks_;
        const auto limit = rows.block_rows_ * rows.width_;
        if (blocks.empty() || blocks.back().size() == limit) {
            blocks.emplace_back().reserve(initial_rows * rows.width_);
            initial_rows = rows.block_rows_;
        }
        auto& block = blocks.back();
        if (block.size() + rows.width_ > block.capacity())
            block.reserve(std::min(limit, block.size() * 2));
        return dynamic_projection<T, Scope>::append_fields(block, row, fields);
    }
};

template<class DB, class T, class Scope, class Write>
result<dynamic_batch<T, Scope>> collect_batch(DB& db, const dynamic_projection<T, Scope>& projection,
                                               select_description description, Write& write)
{
    batch_collector<T, Scope> collector(projection.fields());
    auto read = [&](const auto& row) { return collector.append(row, projection.fields()); };
    auto status = execute_select(db, {description, write, read, collector});
    if (!status)
        return refql::unexpected(std::move(status.error()));
    return std::move(collector.rows);
}

} // namespace detail
} // namespace refql

#endif // REFQL_DYNAMIC_BATCH_H
