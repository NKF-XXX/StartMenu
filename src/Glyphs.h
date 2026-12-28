#pragma once
#include <QColor>
#include <QList>
#include <QRectF>
#include <QString>

class QPainter;

// Собственные значки боковой панели, нарисованные линиями (без картинок).
namespace Glyphs
{
    enum class Kind { Tiles, List, Layers, Documents, Folder, Downloads, Settings, Run, Power, Clipboard, Volume, VolumeMute, Sun, Moon,
                      Star, Heart, Home, Globe, Window, Bolt, Music, Pencil,
                      Reset, Skip, Play, Pause, Lap, Check, // значки таймера и галочка заметок
                      Render, Chat };                       // «Ждёт вас»: рендер и Claude
    void draw(QPainter& p, Kind kind, const QRectF& box, const QColor& color, const QColor& background);

    // Значки, из которых можно выбрать для своей кнопки на боковой панели (хранятся в настройках по короткому имени).
    QList<Kind> customKinds();
    QString name(Kind kind);                       // «star», «folder»…
    bool fromName(const QString& name, Kind* out); // false — такого значка нет
}
