#pragma once
#include <QString>
#include <QPair>

namespace v233::cache {
QString Root();
QPair<qint64, int> Usage(const QString& root);
void Touch(const QString& path);
// Returns bytes remaining. A zero cap means unlimited unless clearing explicitly.
qint64 Trim(const QString& root, qint64 limit, bool clear = false);
void Schedule(int capMb);
}  // namespace v233::cache
