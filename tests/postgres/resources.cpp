#include "check.hpp"

#include <array>

using namespace refql::postgres;
using test::require;

void locks(connection& db)
{
    auto other = test::open();
    constexpr auto session = lock_scope::session;
    constexpr auto shared = lock_mode::shared;
    constexpr lock_pair pair{-123, 1234};
    CHECK(!advisory_lock(db, pair));
    auto tx = require(db.begin_transaction());
    require(advisory_lock(db, pair));
    CHECK(!require(try_advisory_lock(other, pair, session)));
    require(tx.rollback());
    CHECK(require(try_advisory_lock(other, pair, session)));
    CHECK(!require(try_advisory_lock(db, pair, session, shared)));
    CHECK(require(advisory_unlock(other, pair)));
    require(advisory_lock(db, 65, session, shared));
    CHECK(require(try_advisory_lock(other, 65, session, shared)));
    CHECK(require(advisory_unlock(other, 65, shared)));
    CHECK(!require(try_advisory_lock(other, 65, session)));
    CHECK(require(advisory_unlock(db, 65, shared)));
}

void objects(connection& db)
{
    CHECK(!create_large_object(db) && !open_large_object(db, 1));
    auto tx = require(db.begin_transaction());
    auto id = require(create_large_object(db));
    CHECK(id && !open_large_object(db, 0));
    std::array bytes{std::byte{1}, std::byte{}, std::byte{255}};
    {
        auto handle = require(open_large_object(db, id, object_access::read_write));
        auto obj = std::move(handle);
        CHECK(!handle.tell() && !db.close() && !db.execute("SELECT 1"));
        CHECK(!tx.commit() && !tx.rollback() && !tx.make_savepoint());
        CHECK(require(obj.write(bytes)) == 3 && require(obj.tell()) == 3);
        CHECK(require(obj.seek(-3, seek_origin::end)) == 0);
        decltype(bytes) read{};
        CHECK(require(obj.read(read)) == 3 && read == bytes);
        CHECK(require(obj.read(read)) == 0);
        CHECK(require(obj.seek(5000000000LL)) == 5000000000LL);
        CHECK(!obj.truncate(-1));
        require(obj.truncate(2));
        require(obj.close());
        require(obj.close());
        CHECK(!obj.tell());
    }
    {
        auto obj = require(open_large_object(db, id));
        CHECK(!obj.write(bytes) && !obj.truncate(0));
        CHECK(require(obj.seek(0, seek_origin::end)) == 2);
    }
    require(unlink_large_object(db, id));
    require(tx.commit());

    auto abandoned = [&] {
        auto nested = require(db.begin_transaction());
        return require(open_large_object(db, require(create_large_object(db))));
    }();
    CHECK(!abandoned.tell());
    require(abandoned.close());
    CHECK(require(db.transaction_status()) == transaction_state::idle);
}

int main()
{
    auto db = test::open();
    locks(db);
    objects(db);
    require(db.close());
}
