#include "file_ops.hpp"
#include "localization.hpp"
#include <windows.h>
#include <algorithm>

namespace fs = std::filesystem;

bool pathInside(const fs::path& path, const fs::path& parent) {
    if (path.empty() || parent.empty()) return false;
    std::error_code ec;
    auto childPath = fs::weakly_canonical(path, ec);
    if (ec) return false;
    auto parentPath = fs::weakly_canonical(parent, ec);
    if (ec) return false;
    auto child = childPath.begin();
    for (auto part = parentPath.begin(); part != parentPath.end(); ++part, ++child) {
        if (child == childPath.end() || _wcsicmp(child->c_str(), part->c_str()) != 0) return false;
    }
    return true;
}

static bool hasReparsePoint(const fs::path& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

bool copySpriteEntry(const fs::path& source, const fs::path& destinationFolder, fs::path& copied, std::wstring& error) {
    copied.clear(); error.clear();
    std::error_code ec;
    const bool directory = fs::is_directory(source, ec);
    if (ec || (!directory && !fs::is_regular_file(source, ec)) || ec || !fs::is_directory(destinationFolder, ec) || ec) {
        error = L"Source ou dossier de destination inaccessible."; return false;
    }
    if (hasReparsePoint(source)) { error = L"La copie d’un lien de système de fichiers n’est pas prise en charge."; return false; }
    if (directory && pathInside(destinationFolder, source)) {
        error = L"Impossible de copier un dossier dans lui-même ou dans un de ses sous-dossiers."; return false;
    }
    if (directory) {
        for (fs::recursive_directory_iterator item(source, ec), end; !ec && item != end; item.increment(ec)) {
            if (hasReparsePoint(item->path())) {
                error = L"Le dossier contient un lien de système de fichiers : " + item->path().native(); return false;
            }
        }
        if (ec) { error = L"Impossible de lire le contenu du dossier source."; return false; }
    }
    const auto name = source.filename();
    if (name.empty()) { error = L"Nom de source invalide."; return false; }
    const auto sidecar = source.parent_path() / L".spriteeditor" / name;
    const bool png = !directory && _wcsicmp(source.extension().c_str(), L".png") == 0;
    const bool hasSidecar = png && fs::exists(sidecar, ec);
    if (ec || (hasSidecar && !fs::is_directory(sidecar, ec)) || ec) {
        error = L"Impossible de vérifier les calques du sprite."; return false;
    }
    if (hasSidecar) {
        for (fs::recursive_directory_iterator item(sidecar, ec), end; !ec && item != end; item.increment(ec)) {
            if (hasReparsePoint(item->path())) { error = L"Les calques contiennent un lien de système de fichiers."; return false; }
        }
        if (ec || hasReparsePoint(sidecar)) { error = L"Impossible de lire les calques du sprite."; return false; }
    }
    for (unsigned n = 0; n < 10000; ++n) {
        const auto copyLabel = ui::english ? L" - Copy" : L" - Copie";
        const auto suffix = n == 0 ? std::wstring{} : (n == 1 ? std::wstring(copyLabel) : std::wstring(copyLabel) + L" (" + std::to_wstring(n) + L")");
        const auto targetName = n == 0 ? name : fs::path(directory ? name.native() + suffix : source.stem().native() + suffix + source.extension().native());
        const auto target = destinationFolder / targetName;
        const auto targetSidecar = destinationFolder / L".spriteeditor" / targetName;
        if (fs::exists(target, ec) || (hasSidecar && fs::exists(targetSidecar, ec))) {
            if (ec) break;
            continue;
        }
        if (ec) break;
        if (directory) {
            if (!fs::create_directory(target, ec)) { if (!ec) continue; break; }
            fs::copy(source, target, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
        } else {
            if (!fs::copy_file(source, target, fs::copy_options::none, ec)) {
                if (ec == std::errc::file_exists) { ec.clear(); continue; }
                break;
            }
            if (hasSidecar) {
                fs::create_directories(targetSidecar.parent_path(), ec);
                if (!ec && !fs::create_directory(targetSidecar, ec) && !ec) ec = std::make_error_code(std::errc::file_exists);
                if (!ec) fs::copy(sidecar, targetSidecar, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
            }
        }
        if (ec) { error = L"Copie incomplète dans « " + target.native() + L" »."; return false; }
        copied = target;
        return true;
    }
    error = L"Impossible de créer une copie sans remplacer un fichier existant."; return false;
}


bool validEntryName(const std::wstring& name) {
    if (name.empty() || name == L"." || name == L".." || name.back() == L'.' || name.back() == L' ') return false;
    if (std::any_of(name.begin(), name.end(), [](wchar_t c) { return c < 32 || std::wstring(L"<>:\"/\\|?*").find(c) != std::wstring::npos; })) return false;
    auto base = name.substr(0, name.find(L'.'));
    std::transform(base.begin(), base.end(), base.begin(), towupper);
    if (base == L"CON" || base == L"PRN" || base == L"AUX" || base == L"NUL") return false;
    if (base.size() == 4 && (base.substr(0, 3) == L"COM" || base.substr(0, 3) == L"LPT") && base[3] >= L'1' && base[3] <= L'9') return false;
    return true;
}

std::filesystem::path rebaseEntryPath(const fs::path& path, const fs::path& source, const fs::path& destination) {
    if (path.empty() || source.empty()) return path;
    auto current = path.lexically_normal();
    const auto old = source.lexically_normal();
    auto part = current.begin();
    for (auto prefix = old.begin(); prefix != old.end(); ++prefix, ++part) {
        if (part == current.end() || _wcsicmp(part->c_str(), prefix->c_str()) != 0) return path;
    }
    fs::path result = destination;
    while (part != current.end()) result /= *part++;
    return result;
}

static bool moveWithoutReplace(const fs::path& source, const fs::path& destination) {
    if (source.native() == destination.native()) return true;
    if (_wcsicmp(source.c_str(), destination.c_str()) != 0) return MoveFileW(source.c_str(), destination.c_str()) != FALSE;
    // Windows may reject a case-only rename, so use a temporary name in the same folder.
    for (unsigned i = 0; i < 1000; ++i) {
        const auto temporary = source.parent_path() / (L".spriteeditor-rename-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(i));
        if (!MoveFileW(source.c_str(), temporary.c_str())) {
            if (GetLastError() == ERROR_ALREADY_EXISTS || GetLastError() == ERROR_FILE_EXISTS) continue;
            return false;
        }
        if (MoveFileW(temporary.c_str(), destination.c_str())) return true;
        MoveFileW(temporary.c_str(), source.c_str());
        return false;
    }
    return false;
}

bool renameSpriteEntry(const fs::path& sourceInput, const std::wstring& name, fs::path& renamed, std::wstring& error) {
    const fs::path source = sourceInput;
    renamed.clear(); error.clear();
    if (!validEntryName(name)) { error = L"Nom invalide : évitez les caractères interdits et les noms réservés de Windows."; return false; }
    const DWORD attributes = GetFileAttributesW(source.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        error = L"L’élément est inaccessible ou est un lien de système de fichiers."; return false;
    }
    const auto target = source.parent_path() / name;
    if (source.native() == target.native()) { renamed = source; return true; }
    std::error_code ec;
    if (fs::exists(target, ec) && !fs::equivalent(source, target, ec)) {
        error = L"Un élément portant ce nom existe déjà."; return false;
    }
    if (ec) { error = L"Impossible de vérifier le nom demandé."; return false; }
    const bool png = !(attributes & FILE_ATTRIBUTE_DIRECTORY) && _wcsicmp(source.extension().c_str(), L".png") == 0;
    const auto oldLayers = source.parent_path() / L".spriteeditor" / source.filename();
    const auto newLayers = source.parent_path() / L".spriteeditor" / target.filename();
    const bool layersExist = png && fs::exists(oldLayers, ec);
    if (ec) { error = L"Impossible de vérifier les calques du sprite."; return false; }
    if (layersExist && fs::exists(newLayers, ec) && !fs::equivalent(oldLayers, newLayers, ec)) {
        error = L"Des calques existent déjà sous ce nom."; return false;
    }
    if (ec) { error = L"Impossible de vérifier les calques du sprite."; return false; }
    if (layersExist && !moveWithoutReplace(oldLayers, newLayers)) { error = L"Impossible de renommer les calques."; return false; }
    if (!moveWithoutReplace(source, target)) {
        if (layersExist && !moveWithoutReplace(newLayers, oldLayers)) {
            error = L"Le renommage a échoué et les calques restent sous leur nouveau nom : " + newLayers.native(); return false;
        }
        error = L"Impossible de renommer le sprite."; return false;
    }
    renamed = target;
    return true;
}


bool moveSpriteEntry(const fs::path& sourceInput, const fs::path& destinationFolder, fs::path& moved, std::wstring& error) {
    const fs::path source = sourceInput;
    moved.clear(); error.clear();
    const DWORD attributes = GetFileAttributesW(source.c_str());
    const DWORD targetAttributes = GetFileAttributesW(destinationFolder.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || targetAttributes == INVALID_FILE_ATTRIBUTES ||
        !(targetAttributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) || (targetAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        error = L"Source ou destination inaccessible, ou lien non pris en charge."; return false;
    }
    const bool directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (directory && pathInside(destinationFolder, source)) {
        error = L"Impossible de déplacer un dossier dans lui-même ou dans un de ses sous-dossiers."; return false;
    }
    const auto target = destinationFolder / source.filename();
    std::error_code ec;
    if (fs::exists(target, ec)) {
        if (fs::equivalent(source, target, ec) && !ec) { moved = source; return true; }
        error = L"Un élément portant ce nom existe déjà dans le dossier de destination."; return false;
    }
    if (ec) { error = L"Impossible de vérifier le dossier de destination."; return false; }
    const bool png = !directory && _wcsicmp(source.extension().c_str(), L".png") == 0;
    const auto oldLayers = source.parent_path() / L".spriteeditor" / source.filename();
    const auto newLayers = destinationFolder / L".spriteeditor" / source.filename();
    const bool layers = png && fs::exists(oldLayers, ec);
    if (ec || (layers && fs::exists(newLayers, ec)) || ec) {
        error = L"Les calques de destination existent déjà ou sont inaccessibles."; return false;
    }
    if (layers) {
        fs::create_directories(newLayers.parent_path(), ec);
        if (ec || !MoveFileW(oldLayers.c_str(), newLayers.c_str())) {
            error = L"Impossible de déplacer les calques du sprite."; return false;
        }
    }
    if (!MoveFileW(source.c_str(), target.c_str())) {
        if (layers && !MoveFileW(newLayers.c_str(), oldLayers.c_str())) {
            error = L"Déplacement interrompu ; les calques se trouvent dans « " + newLayers.native() + L" »."; return false;
        }
        error = L"Impossible de déplacer cet élément."; return false;
    }
    moved = target; return true;
}
