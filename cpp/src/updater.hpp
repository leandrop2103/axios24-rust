#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <tuple>

namespace axios24 {

inline constexpr const char* GITHUB_REPO = "leandrop2103/axios24-rust";
inline constexpr const char* CURRENT_VERSION = "0.5.0";

struct ReleaseUpdateInfo {
    std::string tag;
    std::string version;
    std::string notes;
    std::string download_url;
};

void cleanup_old_exe();
std::tuple<uint32_t, uint32_t, uint32_t> parse_semver(const std::string& v);
bool is_newer_version(const std::string& remote, const std::string& current);
std::optional<ReleaseUpdateInfo> parse_github_release_json(const std::string& json);
bool fetch_latest_release(std::optional<ReleaseUpdateInfo>& out_info, std::string& err_msg);
bool download_and_hot_update(const std::string& download_url, std::string& err_msg);

} // namespace axios24
