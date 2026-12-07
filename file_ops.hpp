#pragma once
#include <filesystem>
#include <string>

bool copySpriteEntry(const std::filesystem::path& source, const std::filesystem::path& destinationFolder,
                     std::filesystem::path& copied, std::wstring& error);
bool pathInside(const std::filesystem::path& path, const std::filesystem::path& parent);

bool validEntryName(const std::wstring& name);
bool renameSpriteEntry(const std::filesystem::path& source, const std::wstring& name,
                       std::filesystem::path& renamed, std::wstring& error);
std::filesystem::path rebaseEntryPath(const std::filesystem::path& path, const std::filesystem::path& source,
                                      const std::filesystem::path& destination);

bool moveSpriteEntry(const std::filesystem::path& source, const std::filesystem::path& destinationFolder,
                     std::filesystem::path& moved, std::wstring& error);
