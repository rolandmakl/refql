#ifndef REFQL_ASYNC_STREAM_H
#define REFQL_ASYNC_STREAM_H

#include <refql/async.hpp>

namespace refql::async {

struct stream_options
{
    std::size_t capacity = 32;
    submission_options submission{};
};

namespace detail {

template<class Row>
struct channel
{
    using read = std::optional<Row>;
    const std::size_t capacity;
    std::mutex mutex;
    std::condition_variable_any room;
    std::deque<Row> rows;
    std::optional<completion<read>> reader;
    bool finished = false;
    std::optional<error> failure;
    std::exception_ptr exception;

    explicit channel(std::size_t n) : capacity(n) {}

    void terminal(completion<read>& output, std::unique_lock<std::mutex>& lock)
    {
        auto thrown = std::exchange(exception, {});
        auto error = std::exchange(failure, std::nullopt);
        lock.unlock();
        if (thrown)
            output.set_exception(thrown);
        else if (error)
            output.set_value(unexpected(std::move(*error)));
        else
            output.set_value(read{});
    }

    operation<read> next()
    {
        completion<read> output;
        auto op = output.consumer();
        std::unique_lock lock(mutex);
        if (!rows.empty()) {
            read row(std::in_place, std::move(rows.front()));
            rows.pop_front();
            lock.unlock();
            room.notify_one();
            output.set_value(std::move(row));
        } else if (reader) {
            lock.unlock();
            output.set_value(detail::failure(errc::read_pending, "another stream read is pending"));
        } else if (finished) {
            terminal(output, lock);
        } else {
            reader.emplace(std::move(output));
        }
        return op;
    }

    void finish(std::future<result<void>> ready)
    {
        std::unique_lock lock(mutex);
        try {
            auto status = ready.get();
            if (!status)
                failure.emplace(std::move(status.error()));
        } catch (...) {
            exception = std::current_exception();
        }
        finished = true;
        auto waiting = std::exchange(reader, std::nullopt);
        if (waiting)
            terminal(*waiting, lock);
    }

    template<class Cursor>
    result<void> produce(Cursor& cursor, std::stop_token stop, std::stop_token closing,
                         std::optional<clock::time_point> deadline)
    {
        std::stop_source interrupt;
        auto request = [&] { interrupt.request_stop(); };
        std::stop_callback cancel(stop, request);
        std::stop_callback shutdown(closing, request);
        for (;;) {
            std::unique_lock lock(mutex);
            room.wait(lock, interrupt.get_token(), [&] { return rows.size() < capacity; });
            lock.unlock();
            if (interrupt.stop_requested()) {
                auto closed = cursor.close();
                if (!closed)
                    return closed;
                return interrupted(deadline && clock::now() >= *deadline
                    ? errc::deadline_exceeded : errc::cancelled);
            }
            auto row = cursor.next();
            if (!row)
                return unexpected(std::move(row.error()));
            if (!*row)
                return cursor.close();
            lock.lock();
            if (reader) {
                auto waiting = std::exchange(reader, std::nullopt);
                lock.unlock();
                waiting->set_value(std::move(*row));
            } else {
                rows.emplace_back(std::move(**row));
            }
        }
    }
};

} // namespace detail

/// Single consumer, one outstanding next(). Never transfer the live cursor.
template<class Row>
class row_stream
{
    std::shared_ptr<detail::channel<Row>> channel_;
    operation<void> delivery_;

public:
    using row_type = Row;
    row_stream(std::shared_ptr<detail::channel<Row>> channel, operation<void> delivery)
        : channel_(std::move(channel)), delivery_(std::move(delivery)) {}
    REFQL_COPY_PROTECTOR(row_stream);
    row_stream(row_stream&&) noexcept = default;
    row_stream& operator=(row_stream&& other) noexcept
    {
        if (this != &other) {
            cancel();
            channel_ = std::move(other.channel_);
            delivery_ = std::move(other.delivery_);
        }
        return *this;
    }
    ~row_stream() { cancel(); }

    bool cancel() const { return delivery_.cancel(); }
    [[nodiscard]] operation<std::optional<Row>> next() { return channel_->next(); }
};

/// Open and drive a cursor on the worker. Source may be a pool or a prepared handle.
template<class Source, class F>
[[nodiscard]] auto stream_from(const Source& source, F open, stream_options options = {})
{
    using cursor = typename std::invoke_result_t<F, typename Source::source_type&>::value_type;
    using row = typename cursor::row_type;
    static_assert(detail::transferable<typename Source::connection_type, row>, "streams require owning rows");
    auto pipe = std::make_shared<detail::channel<row>>(options.capacity);
    auto job = source.schedule([pipe, open = std::move(open), closing = source.shutdown_token(),
                                deadline = options.submission.deadline]
        (typename Source::source_type& db, std::stop_token stop) mutable -> result<void> {
        if (!pipe->capacity)
            return detail::failure(errc::invalid_options, "zero async stream capacity");
        if (closing.stop_requested())
            return detail::interrupted(errc::cancelled);
        auto rows = std::invoke(std::move(open), db);
        if (!rows)
            return unexpected(std::move(rows.error()));
        return pipe->produce(*rows, stop, closing, deadline);
    }, options.submission);
    auto done = std::move(job).on_complete([pipe](auto ready) { pipe->finish(std::move(ready)); });
    return row_stream<row>(std::move(pipe), std::move(done));
}

} // namespace refql::async

#endif // REFQL_ASYNC_STREAM_H
