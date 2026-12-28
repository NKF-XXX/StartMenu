#pragma once
#include <QColor>
#include <QFont>
#include <QRectF>
#include <QString>
#include <QVariantAnimation>
#include <functional>

class QPainter;
class QWidget;

// Общий вид окна настроек: цвета (из темы и акцента меню), шрифты, отступы, анимации.
// Компоненты рисуют себя цветами SetUi::pal(); окно пересчитывает палитру, когда меняется тема или акцент.
namespace SetUi
{
    // Сетка отступов
    constexpr int S4 = 4, S8 = 8, S12 = 12, S16 = 16, S24 = 24;
    constexpr int ContentMax = 720;   // максимальная ширина колонки контента
    constexpr int NavWidth = 248;     // ширина левой навигации
    constexpr int AnimMs = 170;       // обычная длительность анимации

    struct Palette
    {
        bool light = false;
        QColor window;        // фон окна (под карточками)
        QColor nav;           // фон левой панели
        QColor card;          // карточка-группа
        QColor cardBorder;    // тонкая рамка карточки
        QColor divider;       // линия между строками
        QColor hover;         // подсветка под курсором (полупрозрачная)
        QColor pressed;
        QColor text;
        QColor subText;       // пояснения (контраст ≥ 4.5 на карточке)
        QColor disabledText;
        QColor accent;        // акцент для индикаторов на фоне (контраст ≥ 3 к карточке)
        QColor accentFill;    // заливка акцентных кнопок и включённых переключателей
        QColor onAccent;      // текст/значок поверх accentFill (контраст ≥ 4.5)
        QColor accentText;    // акцент как цвет текста (ссылки, найденное; ≥ 4.5)
        QColor control;       // фон кнопок и полей
        QColor controlHover;
        QColor controlBorder;
        QColor trackOff;      // дорожка выключенного переключателя
        // То же, но с прозрачностью меню — только для самого окна настроек (окошкам и подсказкам — плотные цвета выше)
        QColor windowFill, navFill, cardFill, trayFill;
        QColor navBack;       // что на самом деле видно под значками левой панели (непрозрачный)
    };

    const Palette& pal();
    // Пересчитать палитру из Theme (Settings::apply уже вызван). true — цвета поменялись.
    bool updatePalette();
    // Плотность окна настроек (1 — сплошное), вид «наоборот» (тёмный в светлой теме и светлый в тёмной) и что под окном
    void setGlass(double dense, bool swapped, const QColor& under);
    // Кнопки и поля плавно подсвечиваются под курсором (ставится один раз на программу настроек)
    void installHoverGlow();
    QString styleSheet();             // QSS для стандартных контролов (кнопки, списки, поля, ползунки)

    enum class Font { Body, PageTitle, GroupTitle, RowTitle, RowDesc, Small, Nav };
    QFont font(Font role);

    int cardRadius();                 // скругление карточек — от стиля меню (Theme::GroupRadius), 4…10
    double contrast(const QColor& a, const QColor& b);           // WCAG
    QColor ensureContrast(QColor fg, const QColor& bg, double ratio); // сдвигает яркость fg до нужного контраста
    QColor alpha(QColor c, int a);
    // Кольцо фокуса с клавиатуры: 2 px, цвет текста α 0,6, отступ 1 от контура — одно на все самописные контролы
    void drawFocusRing(QPainter& g, const QRectF& control, qreal radius);

    // Анимации выключены, если в меню «Анимация: нет» или в Windows отключены анимации интерфейса.
    bool animationsEnabled();

    // Плавное значение 0…1 для отрисовки (наведение, выбор, раскрытие). Обновляет только свой виджет.
    class Tween : public QVariantAnimation
    {
    public:
        Tween(QWidget* target, qreal* value, int ms = AnimMs);
        void to(qreal target);        // плавно, а если анимации выключены или виджет скрыт — сразу
        void jump(qreal target);      // сразу, без анимации
        std::function<void(qreal)> onStep; // необязательно: что сделать на каждом шаге (кроме update())

    private:
        QWidget* m_target;
        qreal* m_value;
    };
}
