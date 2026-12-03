#pragma once

#include <QJsonObject>
#include <QVariant>

// PublicVariables retains implicitly shared QVariantMaps. Reuse the converted
// state while its source is unchanged, including across thousands of face rows.
// Comparing the source also invalidates the cache after a remesh or project close.
class GeometryBindingStateCache
{
public:
    QJsonObject read(const QVariant& source) const
    {
        if (source != m_source)
        {
            m_source = source;
            m_state = QJsonObject::fromVariantMap(source.toMap());
        }
        return m_state;
    }

private:
    mutable QVariant m_source;
    mutable QJsonObject m_state;
};
