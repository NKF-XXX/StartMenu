#pragma once
#include <QColor>
#include <QWidget>

#include "SettingsUi.h"

// Превью для настроек: маленькие эскизы меню, нарисованные QPainter цветами текущей темы и стиля.
// Base — PreviewWidget (PreviewWidget.cpp). Эскизы-наследники — заглушки, этап 3 дорисует их в Previews.cpp.
// variant — какой вариант показывать (карточка «Светлая», «Слева»…); -1 — живое значение из Settings.
// Превью перерисовываются сами после каждой правки (PreviewWidget::updateAll из SettingsContext::changed).
class PreviewWidget : public QWidget
{
    Q_OBJECT
public:
    explicit PreviewWidget(int variant = -1, QWidget* parent = nullptr);
    ~PreviewWidget() override;

    int variant() const { return m_variant; }
    void setHovered(bool on);               // карточка под курсором (например, проиграть анимацию)
    bool hovered() const { return m_hovered; }
    qreal hoverProgress() const { return m_hover; } // 0…1 плавно
    void setAspect(qreal widthToHeight);    // для отдельного превью вне карточки (по умолчанию 16:10)

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
    QSize sizeHint() const override;

    static void updateAll();                // перерисовать все видимые превью

    // Цвета меню для эскиза (из Theme после Settings::apply)
    struct Look
    {
        bool light = false;
        QColor panel;       // фон меню с непрозрачностью
        QColor text, subText, accent;
        QColor group, tile; // подложки групп и плиток
        QColor border;      // рамка окна (прозрачная, если выключена)
        int radius = 12;    // скругление окна меню
        int tileRadius = 4;
    };
    static Look look();
    static Look look(bool light);          // то же, но в заданной теме (для карточек темы)

protected:
    void paintEvent(QPaintEvent* e) override;
    virtual void paintPreview(QPainter& p, const QRectF& r) = 0;
    virtual void hoverChanged(bool on) { Q_UNUSED(on) }

    // Помощники для эскизов
    static void paintWallpaper(QPainter& p, const QRectF& r);                 // нейтральный фон
    static void paintMenu(QPainter& p, const QRectF& r, const Look& l, bool labels = true, int fill = 0); // мини-меню
    static void paintTile(QPainter& p, const QRectF& r, const Look& l, const QColor& icon, bool label, int fill);

public:
    static QColor stubColor(int i);                                          // серые «значки»

private:
    int m_variant;
    bool m_hovered = false;
    qreal m_hover = 0;
    qreal m_aspect = 1.6;
    SetUi::Tween* m_hoverAnim = nullptr;
};

// ---------- Заглушки превью (этап 3 дорисует) ----------
// Внешний вид
class StylePreview : public PreviewWidget          // variant: Skin::Kind 0…3
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class PresetPreview : public PreviewWidget         // variant: номер набора (Settings::preset)
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class ThemePreview : public PreviewWidget          // variant: тема 0 тёмная, 1 светлая, 2 как в Windows, 3 по расписанию
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class EffectPreview : public PreviewWidget         // variant: Effect 0 сплошной, 1 стекло Windows, 2 своё размытие; -1 живой
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class CornerPreview : public PreviewWidget         // живой: скругление углов и рамка
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
// Плитки и группы
class TileSizePreview : public PreviewWidget       // живой: 4 размера плиток при текущей ячейке
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class LabelsPreview : public PreviewWidget         // variant: 1 с подписями, 0 без
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class TileFillPreview : public PreviewWidget       // variant: заливка 0 нет, 1 цвет иконки, 2 размытая иконка
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class ViewModePreview : public PreviewWidget       // variant: 0…2 папки (как у группы, строкой, плиткой), 3…5 то же для ссылок
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class AdaptivePreview : public PreviewWidget       // variant: 1 подстраиваться, 0 нет; -1 живой
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
// Меню и окно
class WindowPlacementPreview : public PreviewWidget // variant: Position 0 центр, 1 слева; -1 живой (с отступом и размером)
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class AnimationPreview : public PreviewWidget      // variant: Animation 0 нет, 1 появление, 2 выезд (проигрывается при наведении)
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class PowerMenuPreview : public PreviewWidget      // живой: какие пункты в меню питания
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
// Виджеты
class MixerPlacementPreview : public PreviewWidget // variant: 0 выкл, 1 слева, 2 справа, 3 свободно
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class FoldPlacePreview : public PreviewWidget      // куда сворачиваются виджеты; variant: widgetFold
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class DockedWidgetPreview : public PreviewWidget   // виджет «в меню»: карточка среди плиток
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class PlayerPreview : public PreviewWidget         // variant: mediaPlayer 0 нет, 1 компактный, 2 панель
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class PlayerArtPreview : public PreviewWidget      // variant: mediaArt 0 миниатюра, 1 на весь фон
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class ClipboardPreview : public PreviewWidget      // кнопка буфера обмена слева с точкой
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
class SystemMonitorPreview : public PreviewWidget  // нижняя строка с ЦП / ОЗУ / ГП / диском
{ public: using PreviewWidget::PreviewWidget; protected: void paintPreview(QPainter& p, const QRectF& r) override; };
