#pragma once
#include <QAbstractButton>
#include <QList>
#include <QWidget>
#include <functional>

#include "../Settings.h"
#include "Previews.h"

class QLabel;
class QPushButton;
class QVBoxLayout;
class SideRow;

// Редактор боковой панели для настроек: список кнопок (тянуть строку мышью, переключатель «показывать»),
// свои кнопки (добавить, изменить, удалить; до 8) и «По умолчанию». Правит Settings::sideLayout / sideCustom
// и вызывает onEdited — раздел после этого вызывает SettingsContext::changed().
class SidebarEditor : public QWidget
{
public:
    explicit SidebarEditor(QWidget* parent = nullptr);
    void reload();                          // перечитать из Settings (после сброса, загрузки с диска); onEdited не вызывается
    std::function<void()> onEdited;

private:
    friend class SideRow;
    void rebuild();
    void commit();                          // записать порядок в Settings и сообщить разделу
    int indexOf(const SideRow* row) const;
    void moveRow(int from, int to);
    void setVisibleAt(int index, bool on);
    void addCustom();
    void editCustom(const QString& id);
    void removeCustom(const QString& id);
    void resetAll();
    void updateCounter();

    QList<SideEntry> m_entries;
    QList<SideRow*> m_rows;
    QVBoxLayout* m_list = nullptr;
    QLabel* m_counter = nullptr;
    QPushButton* m_addBtn = nullptr;
};

// Выбор метрик монитора: пять кнопок-«таблеток» (ЦП, ОЗУ, ГП, диск, видеопамять) с битовой маской, как Settings::monitorMetrics.
class MetricChips : public QWidget
{
public:
    explicit MetricChips(QWidget* parent = nullptr);
    explicit MetricChips(const QStringList& names, QWidget* parent = nullptr); // свои подписи: бит i — names[i]
    void setMask(int mask);                 // без onChanged
    int mask() const;
    std::function<void(int)> onChanged;

private:
    QList<QAbstractButton*> m_chips;
};

// Эскиз меню с боковой панелью и нижней строкой — по живым настройкам. variant: 0 — подсвечена боковая панель, 1 — нижняя строка.
class SideFramePreview : public PreviewWidget
{
public:
    using PreviewWidget::PreviewWidget;

protected:
    void paintPreview(QPainter& p, const QRectF& r) override;
};
