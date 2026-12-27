#include "check.hpp"

#include <array>

using namespace refql::sqlite;
using test::require;

static_assert(!std::is_copy_constructible_v<backup> && !std::is_copy_constructible_v<blob>);

int main()
{
    auto db = require(connection::open(":memory:"));
    require(db.execute("CREATE TABLE records(data BLOB)"));
    require(db.execute("INSERT INTO records VALUES (zeroblob(16384)), (zeroblob(16))"));
    std::array bytes{std::byte{1}, std::byte{2}};
    {
        auto tx = require(db.begin_transaction());
        auto stream = require(open_blob(db, "records", "data", 1, blob_access::read_write));
        require(stream.write(16382, bytes));
        CHECK(!stream.write(16383, bytes) && !stream.write(-1, bytes));
        std::array<std::byte, 2> data{};
        require(stream.read(16382, data));
        CHECK(data == bytes && !db.close());
        require(stream.reopen(2));
        CHECK(require(stream.size()) == 16);
        CHECK(!stream.reopen(777) && !stream.size());
        require(tx.rollback());
    }
    {
        auto stream = require(open_blob(db, "records", "data", 1));
        CHECK(!stream.write(0, bytes));
        require(stream.read(16382, bytes));
        CHECK(bytes[0] == std::byte{} && bytes[1] == std::byte{});
        auto moved = std::move(stream);
        CHECK(!stream.size());
        require(moved.close());
        require(moved.close());
    }
    auto dest = require(connection::open(":memory:"));
    require(dest.execute("CREATE TABLE original(id INT)"));
    CHECK(!backup::start(db, db));
    {
        auto stmt = require(dest.prepare("SELECT 1"));
        CHECK(!backup::start(db, dest));
    }
    {
        auto aborted = require(backup::start(db, dest));
        CHECK(require(aborted.step(1)).remaining > 0);
        CHECK(!dest.handle() && !dest.close() && !dest.prepare("SELECT 1") && !dest.begin_transaction());
        CHECK(!db.close() && !dest.filename() && !checkpoint(dest));
    }
    CHECK(dest.prepare("SELECT * FROM original"));
    auto copy = require(backup::start(db, dest));
    CHECK(!copy.step(0));
    while (!copy.done()) {
        auto progress = require(copy.step(2));
        CHECK(progress.total > 0 && progress.remaining >= 0);
    }
    CHECK(!copy.step(1));
    require(copy.finish());
    require(copy.finish());
    CHECK(!dest.prepare("SELECT * FROM original"));
    CHECK(require(open_blob(dest, "records", "data", 1)).size() == 16384);
    if (require(features(dest)).serialization) {
        auto image = require(serialize(dest));
        auto restored = require(deserialize(image));
        image.clear();
        require(restored.execute("INSERT INTO records VALUES (zeroblob(10))"));
        CHECK(require(open_blob(restored, "records", "data", 3)).size() == 10);
        CHECK(!deserialize(bytes));
    } else {
        CHECK(!serialize(dest) || !deserialize({}));
    }
}
