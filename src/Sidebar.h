#pragma once
#include <QList>
#include <QWidget>

#include "Config.h"
#include "HoverFade.h"

class IconCache;

// Левая панель. По умолчанию сверху: «Плитки», «Все приложения», «Буфер обмена» (точка — есть новое).
// Снизу: звук (клик — громкость и устройство, колёсико — громкость), папки быстрого доступа, тема,
// «Параметры», «Выполнить», питание. Порядок, видимость и свои кнопки задаются в настройках (см. SidebarLayout).
// Папку можно добавить, перетащив её из Проводника на панель.
class Sidebar : public QWidget
{
    Q_OBJECT
public:
    explicit Sidebar(QWidget* parent = nullptr);
    enum class Mode { Tiles, AllApps, Clipboard };
    void setMode(Mode m);
    void setClipboardDot(bool on);
    void setUpdateDot(bool on);      // вышла новая версия — точка на «Параметрах»
    void relayout();           // включили/выключили кнопки в настройках
    int buttonCount() const { return int(m_buttons.size()); }
    void setKeyFocus(int i);         // рамка выбора с клавиатуры; -1 — снять
    void triggerButton(int i);
    void setIcons(IconCache* icons);   // откуда брать значки своих кнопок (из файла или программы)

signals:
    void tilesRequested();
    void allAppsRequested();
    void clipboardRequested();
    void soundRequested(const QPoint& globalPos);
    void themeToggleRequested();             // клик по солнцу/луне — сменить светлую/тёмную тему
    void themeModeRequested(int theme);      // выбрали режим в меню кнопки (0..3, как Settings::theme)
    void powerRequested(const QPoint& globalPos);
    void launched();
    void notFound(const QString& name);
    void settingsOpened();
    void updateRequested();                  // «Обновить до версии…» — меню покажет карточку
    void busyChanged(bool busy);

protected:
    bool event(QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    enum class Kind { Tiles, AllApps, Clipboard, Sound, Folder, Settings, Run, Power, More, Theme, Custom };
    struct Button
    {
        Kind kind = Kind::More;
        QRect rect;
        QString id;            // как в SidebarLayout: «tiles», «folder:…», «c:1»
        Item item;             // у папки и своей кнопки: что запускать и откуда брать значок
        QString glyph;         // у своей кнопки: имя значка из набора; пусто — значок из файла
        QString tip;           // у своей кнопки: подсказка (пусто — название)
    };
    bool makeButton(const QString& id, Button& out) const; // false — кнопки сейчас нет (выключен буфер, папку удалили…)
    QString menuText(const Button& b) const;
    int buttonAt(const QPoint& p) const;
    void repaintButton(int i);
    void resetHover();          // подсветка и нажатие — сразу в ноль
    void trigger(const Button& b);
    QString tipFor(const Button& b) const;
    void settingsMenu(const QPoint& globalPos);
    void moreMenu(const QPoint& globalPos);

    QList<Button> m_buttons;
    QList<Button> m_overflow;   // что не поместилось в низкое окно — лежит в кнопке «⋯»
    int m_hover = -1;
    int m_pressed = -1;
    int m_keyFocus = -1;
    Mode m_mode = Mode::Tiles;
    bool m_clipDot = false;
    bool m_updateDot = false;
    bool m_muted = false;
    IconCache* m_icons = nullptr;
    HoverFade m_hoverFade{this, [this](int i) { repaintButton(i); }};
    HoverFade m_pressFade{this, [this](int i) { repaintButton(i); }, HoverFade::PressInMs, HoverFade::PressOutMs, true};
};
