#include "check.hpp"

#include <thread>

using namespace refql::postgres;
using namespace std::chrono_literals;
using test::require;

static_assert(!std::copy_constructible<listener>);

int main()
{
    auto db = test::open();
    auto sender = test::open();
    constexpr auto channel = "MiX\"; SELECT 1; --";
    CHECK(!listen(db, "") && !listen(db, std::string(64, 'x')));
    CHECK(!notify(sender, std::string("a\0b", 3)) && !notify(sender, channel, std::string("a\0b", 3)));
    {
        auto tx = require(db.begin_transaction());
        CHECK(!listen(db, channel));
    }
    require(db.execute("LISTEN existing"));
    CHECK(!listen(db, "existing") && !listen(db, channel));
    CHECK(require(db.execute("SELECT * FROM pg_listening_channels()")).row_count() == 1);
    require(db.execute("UNLISTEN existing"));
    auto session = require(listen(db, channel));
    CHECK(!db.close() && !db.begin_transaction() && !db.execute("SELECT 1"));
    CHECK(!listen(db, "other") && !notify(db, channel));
    CHECK(!session.wait(-1ms) && !session.wait(std::chrono::milliseconds::max()));
    CHECK(!require(session.poll()));
    auto moved = std::move(session);
    CHECK(!session.poll());
    {
        auto tx = require(sender.begin_transaction());
        require(notify(sender, channel, "rolled back"));
        require(tx.rollback());
    }
    {
        auto tx = require(sender.begin_transaction());
        require(notify(sender, channel, "first ' payload"));
        require(notify(sender, channel, "second"));
        CHECK(!require(moved.wait(10ms)));
        require(tx.commit());
    }
    auto first = require(moved.wait(2s));
    CHECK(first && first->channel == channel && first->payload == "first ' payload");
    CHECK(first->sender_pid == require(sender.backend_pid()));
    auto second = require(moved.wait(2s));
    CHECK(second && second->payload == "second");
    CHECK(!require(moved.poll()));
    require(moved.close());
    require(moved.close());
    CHECK(!moved.poll() && db.execute("SELECT 1"));
    {
        auto active = require(listen(db, channel));
        require(notify(sender, channel));
        auto deadline = std::chrono::steady_clock::now() + 2s;
        auto msg = require(active.poll());
        while (!msg && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(1ms);
            msg = require(active.poll());
        }
        CHECK(msg && msg->payload.empty());
    }
    CHECK(require(db.execute("SELECT * FROM pg_listening_channels()")).row_count() == 0);
    require(db.close());
}
