#pragma once

#include <QString>

#include "dockly_native.h"

// Passing QString to and from the text exports of the Rust layer.
namespace Rust {

inline const uint16_t *units(const QString &s) { return reinterpret_cast<const uint16_t *>(s.utf16()); }
inline uint32_t length(const QString &s) { return uint32_t(s.size()); }

// Runs one export that returns text, growing the buffer when asked to.
template <typename Call>
QString text(Call call)
{
    QString out(260, Qt::Uninitialized);
    uint32_t count = 0;
    int32_t status = call(reinterpret_cast<uint16_t *>(out.data()), uint32_t(out.size()), &count);
    if (status == DN_ERR_MORE) {
        out.resize(qsizetype(count));
        status = call(reinterpret_cast<uint16_t *>(out.data()), uint32_t(out.size()), &count);
    }
    // only a bug in the library can get here; a wrong key must not reach the database
    if (status != DN_OK)
        qFatal("dockly_native text call failed with status %d", int(status));
    out.resize(qsizetype(count));
    return out;
}

} // namespace Rust
