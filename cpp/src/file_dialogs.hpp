#pragma once
#include <optional>
#include <string>
#include <vector>

namespace axios24 {

std::optional<std::string> dialog_open_scn_file();
std::optional<std::string> dialog_save_scn_file(const std::string& default_filename);
std::vector<std::string> dialog_open_wav_files();
std::optional<std::string> dialog_pick_folder();

bool read_binary_file_utf8(const std::string& path, std::vector<unsigned char>& out_bytes);
bool write_binary_file_utf8(const std::string& path, const std::vector<unsigned char>& bytes);
std::vector<std::string> list_wav_files_in_folder(const std::string& folder_path);
void open_url_in_browser(const std::string& url);

} // namespace axios24
