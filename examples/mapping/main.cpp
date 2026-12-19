#include "../common.hpp"

struct card
{
    int id;
    [[=refql::column{"book title"}]] std::string title;
    [[=refql::transient{}]] bool edited = false;
};

int main()
{
    using demo::require;
    return demo::run([](backend::connection& db) {
        card input{7, "The Trial", true};
#ifdef EXAMPLE_POSTGRES
        backend::parameter_list args;
        require(bind_record(args, input));
        auto data = require(db.execute(R"(SELECT $2 AS "book title", $1 AS id)", args));
        auto row = require(data.row(0));
#else
        auto stmt = require(db.prepare(R"(SELECT "book title", id FROM
            (SELECT ? AS id, ? AS "book title"))"));
        require(bind_record(stmt, input));
        auto row = require(stmt.step()).value();
#endif
        auto output = require(read_record<card>(row));
        demo::check(output.id == input.id && output.title == input.title && !output.edited);
        std::cout << output.title << '\n';
    });
}
