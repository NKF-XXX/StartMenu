#include "Sections.h"

#include <QDebug>

SectionIndex joined(const SectionIndex& a, const SectionIndex& b)
{
    return SectionIndex(a.list() + b.list());
}

const SettingInfo& SectionIndex::operator[](const QString& id) const
{
    for (const SettingInfo& i : m_list)
        if (i.id == id)
            return i;
    qWarning() << "SectionIndex: нет строки" << id;
    static SettingInfo missing;
    missing = {id, id, {}, {}};
    return missing;
}
