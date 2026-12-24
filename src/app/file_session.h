#pragma once

#include <QString>
#include <functional>
#include <memory>
class QWidget;

namespace v233::viewer {

// One live claim per canonical path, including the synchronous decode interval.
class FileSession {
public:
    enum class Result { Claimed, Existing, Same };
    FileSession();
    ~FileSession();
    Result reserve(const QString& path);
    Result claim(QWidget* window, const QString& path, std::function<void()> reactivate);
    void clear();
private:
    struct State;
    std::unique_ptr<State> state_;
};

struct FileStamp {
    quint64 id = 0, modified = 0, size = 0;
    quint32 volume = 0;
    bool valid = false;
    bool operator==(const FileStamp&) const = default;
};
FileStamp stamp(const QString& path);
enum class DeleteMode { Recycle, Permanent };
bool deletePermanently(const QString& path, FileStamp expected);
bool recycle(QWidget* owner, const QString& path, FileStamp expected);
}
