#include "../common.hpp"

int main()
{
    using demo::require;
    return demo::run([](backend::connection& db) {
        std::string text = "O'Brien";
#ifdef EXAMPLE_POSTGRES
        auto stmt = require(db.prepare("SELECT $1::text"));
        backend::parameter_list args;
        require(bind_value(args, 1, text));
        auto data = require(stmt.execute(args));
        auto row = require(data.row(0));
#else
        auto stmt = require(db.prepare("SELECT ?"));
        require(bind_value(stmt, 1, text));
        auto row = require(stmt.step()).value();
#endif
        auto result = require(read_value<std::string>(row, 0));
        demo::check(result == text);
        std::cout << result << '\n';
    });
}
