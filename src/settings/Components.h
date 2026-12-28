#pragma once
#include <QAbstractButton>
#include <QList>
#include <QPixmap>
#include <QPointer>
#include <QWidget>
#include <functional>

#include "SettingsUi.h"

class QHBoxLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QSlider;
class QSpinBox;
class QVBoxLayout;
class PreviewWidget;

// Одна настройка в индексе поиска. id — уникальный, вида «раздел.поле» («about.language»).
struct SettingInfo
{
    QString id;
    QString title;     // название простыми словами
    QString desc;      // одна строка серого пояснения
    QString keywords;  // синонимы для поиска через пробел (необязательно)
    QString scope;     // чья настройка — приставка к названию в поиске («Микшер · …»), если названия повторяются
};

class SettingRow;
class SettingGroup;
class Collapsible;
class QToolButton;

// Страница раздела: заголовок, прокрутка, колонка контента до ~720 px по центру.
class SettingsPage : public QWidget
{
    Q_OBJECT
public:
    explicit SettingsPage(const QString& title, const QString& subtitle = {}, QWidget* parent = nullptr);

    // Вкладка: всё, что добавляется дальше, попадает на неё. Без вызова страница остаётся сплошной.
    void addTab(const QString& title);
    int tabCount() const { return int(m_tabs.size()); }
    int currentTab() const { return m_tab; }
    void setTab(int index);
    QString tabTitle(int index) const { return m_tabs.value(index).title; }
    QList<SettingRow*> resettable(int tab) const;          // что вернёт сброс этой вкладки
    bool tabMarked(int index) const { return m_tabs.value(index).marked; } // внутри есть изменённое
    SettingGroup* addTop();                              // карточка над вкладками (главный переключатель раздела)
    QString pathOf(const QWidget* w) const;              // «Цвета и фон › Углы и рамка» — где лежит строка

    SettingGroup* addGroup(const QString& title = {});
    Collapsible* addFold(const QString& title);          // раскрывающаяся группа; соседние встают списком
    Collapsible* addAdvanced(const QString& title = {}); // блок «Дополнительно» (свёрнут)
    void addWidget(QWidget* w);                         // любой блок во всю ширину колонки
    QLabel* addHint(const QString& text);               // серый абзац-сноска
    QLabel* addNotice(const QString& text);             // плашка: почему настройки ниже не действуют
    void addSpacing(int px);

    QString title() const { return m_title; }
    QScrollArea* scrollArea() const { return m_scroll; }
    void settle();                                        // довести раскладку до конца сейчас, до перерисовки (окно тянут)
    void refit();                                         // содержимое выросло или сжалось — пересчитать прокрутку
    void scrollToWidget(QWidget* w, bool animate = true); // показать виджет примерно в верхней трети

    // Общая причина, по которой погашены строки страницы. Показывается под той строкой, по которой щёлкнули
    // (или куда привёл поиск), вместе с кнопкой; пустой why() — причины нет.
    void setGate(std::function<QString()> why, const QString& action, std::function<void()> go);
    void showGate(SettingRow* row, const QString& more = {}); // more — что добавить к причине
    void updateGate();                                      // причина исчезла — убрать плашку
    void markChanged();                                     // у строки появилась или пропала отметка «изменено»

signals:
    void tabChanged(int index);
    void marksChanged();

protected:
    void resizeEvent(QResizeEvent* e) override;             // низкое окно: шапка сжимается

private:
    QString m_title;
    struct Tab
    {
        QString title;
        QAbstractButton* button = nullptr;
        QWidget* body = nullptr;
        bool marked = false;
        int scroll = 0;                                  // где остановились: вернёмся на то же место
    };
    QScrollArea* m_scroll = nullptr;
    QVBoxLayout* m_col = nullptr;                        // куда добавлять
    QVBoxLayout* m_root = nullptr;                       // колонка прокрутки
    QVBoxLayout* m_head = nullptr;
    QWidget* m_tabBar = nullptr;
    QHBoxLayout* m_tabRow = nullptr;
    QList<Tab> m_tabs;
    int m_tab = -1;
    int m_refit = 0;                                     // сколько проходов подгонки осталось
    bool m_settling = false;
    void refitStep();
    void updateMarks();
    void setCompact(bool on);
    QWidget* m_headHost = nullptr;
    QLabel* m_pageTitle = nullptr;
    SettingGroup* m_top = nullptr;
    std::function<QString()> m_gateWhy;
    std::function<void()> m_gateGo;
    QString m_gateAction;
    QPointer<QWidget> m_gate;                            // плашка с причиной — одна на страницу
    bool m_marksPending = false;
    bool m_compact = false;
};

// Карточка-группа с тонкой рамкой и необязательным заголовком над ней. Строки разделены линиями.
class SettingGroup : public QWidget
{
    Q_OBJECT
public:
    explicit SettingGroup(const QString& title = {}, QWidget* parent = nullptr);
    void setFlat();                                 // без своей рамки: группа внутри раскрытой строки
    Collapsible* addFold(const SettingInfo& info);  // строка с контролом справа, остальное — по раскрытию

    SettingRow* addRow(const SettingInfo& info);
    SettingRow* addRow(SettingRow* row);
    void addWidget(QWidget* w, bool padded = true); // не строка: превью, список… padded — с отступами 16/12
    QLabel* titleLabel() const { return m_title; }
    void setBare();                                 // без рамки и отступов: тело общей карточки раскрывающейся группы

private:
    QLabel* m_title = nullptr;
    QWidget* m_glyph = nullptr;                     // значок перед заголовком
    QWidget* m_card = nullptr;
    QVBoxLayout* m_rows = nullptr;
};

// Строка настройки: точка «изменено», название, пояснение, метка «для этого стиля», контрол справа или снизу.
class SettingRow : public QWidget
{
    Q_OBJECT
public:
    enum class Place { Auto, Right, Below }; // Auto — справа, а в узком окне переносится вниз

    explicit SettingRow(const SettingInfo& info, QWidget* parent = nullptr);

    void setControl(QWidget* w, Place place = Place::Auto);
    QWidget* control() const { return m_control; }
    void addBelow(QWidget* w);                 // ещё один виджет под строкой (превью, подсказка)

    QString id() const { return m_info.id; }
    bool matches(const QString& id) const { return m_info.id == id || m_aliases.contains(id); }
    void addAlias(const QString& id) { m_aliases << id; } // строка отвечает и за этот id (несколько настроек в одном ряду)
    QStringList aliases() const { return m_aliases; }
    // Настройка сейчас не действует: название, контрол и эскиз гаснут, вместо пояснения — причина. Пусто — действует.
    void setBlocked(const QString& reason);
    QString blockedReason() const { return m_blocked; }
    void setLink(const QString& text, std::function<void()> go); // «перейти туда, где это задаётся» — видна вместе с причиной
    void setCaption();                          // не настройка, а подпись: без названия и контрола
    QString title() const { return m_info.title; }
    QString description() const { return m_info.desc; }
    QString keywords() const { return m_info.keywords; }
    void setTitle(const QString& t);
    void setDescription(const QString& d);     // можно менять на лету (статус, версия)
    void setNow(const QString& now);           // «Сейчас …» перед пояснением, выделено; пусто — без него
    void setKeywords(const QString& k) { m_info.keywords = k; }

    void setPerStyle(bool on);                 // метка «для этого стиля»
    void setModified(bool on);                 // «изменено относительно умолчания»: кнопка «Вернуть», у списков — точка
    bool isModified() const { return m_modified; }
    bool resettable() const;                   // изменена и возвращается целиком: простой контрол, не список-редактор
    void resetValue();
    void setResetHandler(std::function<void()> fn); // вернуть по умолчанию
    void flash();                              // подсветить (найдено поиском)
    void setInnerModified(bool on);            // свёрнутая строка-группа: внутри есть изменённое
    void setCompact(bool on);                  // низкое окно: без пояснения (или с коротким)
    void setShortDescription(const QString& d); // пояснение для низкого окна; пусто — без него

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    bool event(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;          // Delete — вернуть значение по умолчанию
    void contextMenuEvent(QContextMenuEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void changeEvent(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    QRect dotRect() const;
    bool simpleControl() const;                // один контрол-значение: его можно вернуть кнопкой в строке
    void updateReset();                        // показать или спрятать кнопку «Вернуть» и поставить на место
    void placeReset();
    void placeControl();
    void keepHeight();                         // высота не меньше, чем нужно тексту при этой ширине
    void nameControl();                        // setAccessibleName/Description контрола из названия и пояснения строки
    void updateTitleWrap();                    // перенос названия — только если не влезает в строку
    bool canReset() const;                     // с клавиатуры — только у простых контролов, не у списков-редакторов
    void showText();                           // пояснение или причина

    SettingInfo m_info;
    QLabel* m_titleLabel = nullptr;
    QLabel* m_descLabel = nullptr;
    QLabel* m_styleChip = nullptr;
    QLabel* m_innerChip = nullptr;
    QAbstractButton* m_resetButton = nullptr;
    QHBoxLayout* m_titleLine = nullptr;
    QString m_shortDesc;
    QString m_now;
    bool m_compact = false;
    QVBoxLayout* m_below = nullptr;
    QWidget* m_control = nullptr;
    Place m_place = Place::Auto;
    bool m_controlBelow = false;
    bool m_modified = false;
    bool m_innerModified = false; // изменено что-то в свёрнутой группе под строкой
    std::function<void()> m_reset;
    QStringList m_aliases;
    QString m_blocked;
    QPushButton* m_link = nullptr;
    bool m_caption = false;
    qreal m_hover = 0, m_flash = 0, m_dot = 0;
    SetUi::Tween* m_hoverAnim = nullptr;
    SetUi::Tween* m_flashAnim = nullptr;
    SetUi::Tween* m_dotAnim = nullptr;
};

// Квадратная белая кнопка «↺»: у изменённой настройки и у вкладки слева. Слова — в подсказке
class ResetButton : public QAbstractButton
{
    Q_OBJECT
public:
    explicit ResetButton(const QString& tip, QWidget* parent);
    QSize sizeHint() const override;
    void setShown(qreal k);                    // 0…1: появляется на месте точки

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    qreal m_k = 1;
};

// Анимированный переключатель (как в Windows 11). Обычная кнопка с флажком: toggled / setChecked.
class Toggle : public QAbstractButton
{
    Q_OBJECT
public:
    explicit Toggle(QWidget* parent = nullptr);
    void setStateText(bool on);                // подпись «Вкл/Выкл» слева (по умолчанию нет: состояние и так видно по тумблеру)
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;
    bool hitButton(const QPoint& p) const override { return rect().contains(p); }
    void checkStateSet() override;             // и клик, и setChecked (даже с заблокированными сигналами)

private:
    bool m_text = false;
    qreal m_pos = 0, m_hover = 0;
    SetUi::Tween* m_posAnim = nullptr;
    SetUi::Tween* m_hoverAnim = nullptr;
};

// Выбор карточками (до 6 вариантов): картинка (превью-виджет или QPixmap) и подпись.
// Колонки подстраиваются под ширину. Сигнал activated — выбор мышью/клавиатурой.
class CardPicker : public QWidget
{
    Q_OBJECT
public:
    explicit CardPicker(QWidget* parent = nullptr);

    int addCard(const QString& label, PreviewWidget* preview); // карточка забирает превью себе
    int addCard(const QString& label, const QPixmap& pixmap);
    int addCard(const QString& label);                          // без картинки (только подпись)
    void setCardToolTip(int index, const QString& tip);
    void setCardEnabled(int index, bool on);
    void setAspect(qreal widthToHeight);    // пропорции картинки, по умолчанию 16:10
    void setMinCardWidth(int px);           // по умолчанию 140
    int count() const { return int(m_cards.size()); }

    int current() const { return m_current; }
    void setCurrent(int index);             // без сигнала activated

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void activated(int index);

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    int columnsFor(int w) const;
    int cardHeight(int cardW) const;
    void relayout();

    QList<QAbstractButton*> m_cards;
    int m_current = -1;
    qreal m_aspect = 1.6;
    int m_minW = 140;
};

// Ползунок с подписью значения и кнопкой «по умолчанию».
class SliderRow : public QWidget
{
    Q_OBJECT
public:
    SliderRow(int min, int max, const QString& suffix = {}, QWidget* parent = nullptr);

    int value() const;
    void setValue(int v);                   // без сигнала valueChanged
    void setDefault(int v) { m_default = v; } // возвращает кнопка «Вернуть» в строке настройки
    void setStep(int step);
    void setFormatter(std::function<QString(int)> f); // как показывать значение («07:00», «1,5 с»…)
    void setEditable(bool on);              // число можно ввести с клавиатуры (поле вместо подписи)
    QSlider* slider() const { return m_slider; }
    QSize sizeHint() const override;

signals:
    void valueChanged(int v);               // только от пользователя

protected:
    void changeEvent(QEvent* e) override;

private:
    void showValue(int v);

    QSlider* m_slider = nullptr;
    QLabel* m_label = nullptr;
    QSpinBox* m_spin = nullptr;
    QString m_suffix;
    std::function<QString(int)> m_format;
    int m_default = 0;
};

// Кнопка-образец цвета; по клику — выбор цвета.
class ColorButton : public QAbstractButton
{
    Q_OBJECT
public:
    explicit ColorButton(QWidget* parent = nullptr);
    QColor color() const { return m_color; }
    void setColor(const QColor& c);         // без сигнала
    QSize sizeHint() const override { return {52, 30}; }

signals:
    void colorPicked(const QColor& c);      // выбрали в диалоге

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    QColor m_color;
    qreal m_hover = 0;
    SetUi::Tween* m_hoverAnim = nullptr;
};

// Сворачиваемый блок («Дополнительно»): заголовок со стрелкой и группа строк внутри.
class Collapsible : public QWidget
{
    Q_OBJECT
public:
    explicit Collapsible(const QString& title = {}, QWidget* parent = nullptr);
    explicit Collapsible(SettingRow* head, QWidget* parent = nullptr); // заголовок — сама строка настройки

    SettingGroup* group() const { return m_group; }
    SettingRow* addRow(const SettingInfo& info);
    SettingRow* head() const { return m_head; }
    QString title() const;
    void setExpanded(bool on, bool animate = true);
    bool isExpanded() const { return m_expanded; }
    void updateMark();                                        // отметка «внутри есть изменённое»

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void paintEvent(QPaintEvent* e) override;                 // общая карточка заголовка и строк

private:
    void init();
    SettingRow* m_head = nullptr;
    QAbstractButton* m_header = nullptr;
    QWidget* m_body = nullptr;
    SettingGroup* m_group = nullptr;
    bool m_expanded = false;
    qreal m_open = 0;
    SetUi::Tween* m_anim = nullptr;
};

// Кнопка-действие для строки. primary — акцентная (главное действие).
QPushButton* actionButton(const QString& text, bool primary = false);
// Выпадающий список, который не крутится колёсиком без фокуса (страница прокручивается дальше).
class QComboBox;
QComboBox* comboBox(const QStringList& items = {});
// Несколько контролов в одну строку (например, две кнопки справа).
QWidget* hbox(const QList<QWidget*>& widgets, int spacing = SetUi::S8);
