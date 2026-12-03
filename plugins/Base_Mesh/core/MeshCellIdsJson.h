#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QVector>
#include <QtGlobal>
#include <algorithm>
#include <cmath>
#include <limits>

namespace MeshCellIdsJson
{
// Store consecutive cell ids as [first, count]. Keep fragmented lists in the
// legacy representation when ranges would be larger. Order is preserved.
inline void write(QJsonObject& object, const QVector<qint64>& ids)
{
    qsizetype runs = 0;
    for (qsizetype i = 0; i < ids.size(); ++i)
        if (i == 0 || ids[i - 1] == std::numeric_limits<qint64>::max() || ids[i] != ids[i - 1] + 1)
            ++runs;

    QJsonArray values;
    if (runs > 0 && runs * 2 < ids.size())
    {
        for (qsizetype i = 0; i < ids.size();)
        {
            const qsizetype first = i++;
            while (i < ids.size() && ids[i - 1] != std::numeric_limits<qint64>::max() && ids[i] == ids[i - 1] + 1)
                ++i;
            values.append(QJsonArray{ids[first], static_cast<qint64>(i - first)});
        }
        object.remove(QStringLiteral("cell_ids"));
        object["cell_id_ranges"] = values;
    }
    else
    {
        for (qint64 id : ids) values.append(id);
        object.remove(QStringLiteral("cell_id_ranges"));
        object["cell_ids"] = values;
    }
}

// Bound expansion by the actual snapshot cell count, including malformed-file
// checks before allocating. Old projects continue to use cell_ids.
inline bool read(const QJsonObject& object, qint64 cellCount, QVector<qint64>& ids)
{
    ids.clear();
    if (!object.contains(QStringLiteral("cell_id_ranges")))
    {
        const QJsonArray values = object.value("cell_ids").toArray();
        ids.reserve(values.size());
        for (const auto& value : values) ids.append(value.toInteger());
        return true;
    }
    const auto rangeValue = object.value("cell_id_ranges");
    if (!rangeValue.isArray() || cellCount < 0) return false;
    const QJsonArray ranges = rangeValue.toArray();
    qint64 total = 0;
    for (const auto& value : ranges)
    {
        if (!value.isArray()) return false;
        const QJsonArray range = value.toArray();
        if (range.size() != 2 || !range[0].isDouble() || !range[1].isDouble()) return false;
        const double firstValue = range[0].toDouble(), countValue = range[1].toDouble();
        if (!std::isfinite(firstValue) || !std::isfinite(countValue) ||
            firstValue < 0 || firstValue >= cellCount || countValue < 1 || countValue > cellCount ||
            std::floor(firstValue) != firstValue || std::floor(countValue) != countValue) return false;
        const qint64 first = range[0].toInteger(-1), count = range[1].toInteger(-1);
        if (first < 0 || count < 1 || count > cellCount - first || count > cellCount - total) return false;
        total += count;
    }
    ids.reserve(static_cast<qsizetype>(total));
    for (const auto& value : ranges)
    {
        const QJsonArray range = value.toArray();
        const qint64 first = range[0].toInteger(), count = range[1].toInteger();
        for (qint64 offset = 0; offset < count; ++offset) ids.append(first + offset);
    }
    return true;
}
}
