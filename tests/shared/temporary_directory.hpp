#ifndef REFQL_TEST_TEMPORARY_DIRECTORY_H
#define REFQL_TEST_TEMPORARY_DIRECTORY_H

#include <refql/refql.hpp>

#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>

namespace test {

// Keep each file-backed fixture and its SQLite sidecars in an isolated directory.
class temporary_directory
{
    std::filesystem::path path_;

public:
    REFQL_COPY_PROTECTOR(temporary_directory);
    REFQL_MOVE_PROTECTOR(temporary_directory);

    temporary_directory()
    {
        namespace fs = std::filesystem;
        const auto root = fs::temp_directory_path();
        std::random_device random;
        for (int attempt = 0; attempt < 64; ++attempt) {
            path_ = root / ("refql-" + std::to_string(random()) + "-" + std::to_string(random()));
            std::error_code ec;
            // Claim the name atomically, even when tests run in parallel.
            if (fs::create_directory(path_, ec)) {
                fs::permissions(path_, fs::perms::owner_all, ec);
                if (ec) {
                    std::error_code ignored;
                    fs::remove(path_, ignored);
                    throw fs::filesystem_error("setting temporary directory permissions", path_, ec);
                }
                return;
            }
            if (ec && ec != std::errc::file_exists)
                throw fs::filesystem_error("creating temporary directory", path_, ec);
        }
        throw std::runtime_error("could not allocate a unique temporary directory");
    }

    ~temporary_directory() noexcept
    {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    // sqlite3_open expects UTF-8 even when the native path uses wide characters.
    [[nodiscard]] std::string file(const std::filesystem::path& name) const
    {
        const auto utf8 = (path_ / name).u8string();
        return {utf8.begin(), utf8.end()};
    }
};

} // namespace test

#endif // REFQL_TEST_TEMPORARY_DIRECTORY_H
