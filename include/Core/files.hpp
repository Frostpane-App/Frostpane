#pragma once
// Folders and files, for plugins with the permission "files". Only this computer and its drives.
#include <Core/core.hpp>
#include <atomic>

namespace fp {
struct FileItem {
    std::string name, path;
    bool folder = false, hidden = false;
    double size = 0;     // bytes
    long long time = 0;  // of the last change, as FILETIME; in the Recycle Bin of the deletion
    std::string origin;  // only in the Recycle Bin: where it was
};
struct ListRequest {
    std::string path, query;    // with a query: everything below the folder whose name contains it
    std::string sort = "name";  // name, date, size, type
    bool descending = false, hidden = false;
};
struct Listing {
    std::string path, query;
    std::string error;  // "", "missing", "denied" or "failed"
    std::vector<FileItem> items;
    bool more = false;            // the search stopped at its limit
    std::shared_ptr<void> watch;  // a handle that Windows signals when the folder changes
};
constexpr const char* kBin = "recycle-bin";  // instead of a path: everything deleted
/// Can take seconds, so call it on another thread.
Listing listFiles(const ListRequest&, const std::atomic<bool>& cancelled);

struct Place {
    std::string name, path;
    double free = 0, total = 0;  // bytes, only for drives
};
/// The user's folders and then the drives. Read on another thread, see installedApps().
std::shared_ptr<const std::vector<Place>> places();

/// What the window with properties shows.
struct FileInfo {
    long long created = 0, changed = 0, opened = 0;  // FILETIME; of the first one
    bool readOnly = false, hidden = false;
    double size = 0, files = 0, folders = 0;  // with everything inside
    bool ready = false;                       // it is still counting
};
/// Counts on another thread; ask again for a newer result. Null for the first moment.
std::shared_ptr<const FileInfo> fileInfo(const std::vector<std::string>& paths);
/// `what` is "hidden" or "readonly".
bool setAttribute(const std::string& path, const std::string& what, bool on);

struct Opener {
    std::string id, name, icon;
};
/// Programs that can open such a file. Null until it is known.
std::shared_ptr<const std::vector<Opener>> openers(const std::string& path);
/// Something in the Recycle Bin of a drive, and not the bin itself.
bool insideBin(const std::string& path);
/// Gives back what was deleted, with a new name if the old one is taken. Returns the path or "".
std::string restoreFile(const std::string& path);

/// Why this is not a full path on a drive, or "". The file does not have to exist.
std::string pathError(const std::string&);
bool validFileName(const std::string&);
/// Creates a folder with the first free name ("New folder (2)"); returns its path or "".
std::string createFolder(const std::string& in, const std::string& name);
std::string createTextFile(const std::string& in, const std::string& name);  // the same, name without .txt
std::string fileType(const FileItem&);                                       // as Windows calls it, "Text Document"
std::string fileDate(long long time);                                        // in the user's format
}  // namespace fp
