#ifndef REFQL_TEST_SOURCE_LOCATION_H
#define REFQL_TEST_SOURCE_LOCATION_H

#include <version>

#ifdef __cpp_lib_source_location
#include <source_location>
namespace test { using std::source_location; }
#else
// Clang 14 with libstdc++ 11 provides only the library TS interface.
#include <experimental/source_location>
namespace test { using std::experimental::source_location; }
#endif

#endif // REFQL_TEST_SOURCE_LOCATION_H
