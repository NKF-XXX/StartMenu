#pragma once
#include "Flyout.h"
#include "WorkLogic.h"

#include <QPixmap>

class QLineEdit;

// Палитра из скопированных цветов: щелчок по цвету — один, по формату — вся
class PaletteFlyout : public Flyout
{
    Q_OBJECT
public:
    static constexpr int InnerW = 372, Cols = 6, GapX = 6, SwatchH = 44, RowH = 70, HeadH = 28, ChipH = 32;
    PaletteFlyout(const TaskbarLook& look, const QList<QColor>& colors);
    void setColors(const QList<QColor>& colors);
    void setNote(const QString& text);           // ответ справа сверху: «Скопировано»
    QImage snapshot(int hover);                  // для --render-taskbar

signals:
    void copied(const QList<QColor>& colors, PaletteFile::Format format);
    void removed(const QColor& color);
    void saveAse();

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    enum What { None, Color, Cross, Hex, Unreal, Ase };
    struct Btn { QRect r; What what = None; int i = 0; bool operator==(const Btn& o) const { return what == o.what && i == o.i; } };
    void rebuild();
    Btn at(const QPoint& pos) const;
    QRect crossRect(int i) const;
    QList<QColor> m_colors;
    QList<Btn> m_btns;                           // сначала цвета, потом кнопки
    Btn m_hover, m_press;
    QString m_note;
    QTimer m_noteOff;
    static PaletteFile::Format s_format;         // в каком виде отдавать цвета; помнится до перезапуска панели
};

// Работа с файлами: список и что с ними сделать. Полка на панели и правый клик в Проводнике
class ShelfFlyout : public Flyout
{
    Q_OBJECT
public:
    static constexpr int InnerW = 372, RowH = 34, MaxRows = 6, TileH = 60, TileGap = 6, Tiles = 5, NoteH = 20, ChipH = 32, SlideH = 30;
    struct File
    {
        QString path, name;
        qint64 size = -1;                        // -1 — папка или ещё не узнали
        bool missing = false;
        QPixmap icon;
    };
    enum class Do { Open, Convert, Shrink, Zip, Path, Reveal }; // Reveal — без плитки: нажатие на выбранный файл показывает его в Проводнике
    // removable — у файлов есть крестик (на полке); из Проводника список не правят
    ShelfFlyout(const TaskbarLook& look, const QList<File>& files, bool removable = true);
    void setFiles(const QList<File>& files);     // новые первыми
    bool all() const { return m_sel.isEmpty() && hasAll(); } // выбраны «Все файлы»
    void select(const QString& path);
    void setBusy(bool on);
    void setProgress(int permille, const QString& text);
    void setNote(const QString& text, bool error = false);
    void setInfo(const QString& path, const MediaWork::Info& info);
    QImage snapshot(Do panel, const QString& path, int permille); // panel = Open — настройки закрыты; permille < 0 — не работает

    void pressTile(Do panel) { setPanel(panel); }
    void selfPress(Do panel, bool frame = false);                    // проверка: нажать плитку и кнопку, как мышью

signals:
    void act(ShelfFlyout::Do what, const QStringList& files);     // открыть, путь, показать в Проводнике
    void start(const FileWork::Job& job, const QStringList& files);
    void cancel();
    void needInfo(const QString& path);          // длина и вид звука: без них итог не посчитать
    void removed(const QString& path);
    void dragOut(const QString& path);           // перетаскивание ведёт панель: окно за это время может закрыться

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void leaveEvent(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    enum class What { None, Format, Rate, Frame, Size, Slider, Go, Cancel };
    struct Opt { QRect r; What what = What::None; int i = 0; bool operator==(const Opt& o) const { return what == o.what && i == o.i; } };
    struct Sum { int files = 0, fit = 0; qint64 before = 0, after = 0; bool known = true; }; // fit — скольким подходит задание
    bool hasAll() const { return m_files.size() > 1; }                     // первой строкой — «Все файлы»
    int total() const { return static_cast<int>(m_files.size()) + (hasAll() ? 1 : 0); }
    int rows() const { return qMin(MaxRows, total()); }
    int fileOf(int row) const { return row - (hasAll() ? 1 : 0); }          // -1 — «Все файлы»
    QRect rowRect(int shown) const;                                         // shown — номер на экране
    QRect crossRect(int shown) const;
    QRect tileRect(int i) const;
    int rowAt(const QPoint& pos) const;                                     // номер строки с учётом прокрутки; -1 — мимо
    int tileAt(const QPoint& pos) const;
    Opt optAt(const QPoint& pos) const;
    QList<const File*> chosenFiles() const;
    QStringList chosen() const;
    bool open(Do d) const { return m_panel == d; }                          // настройки этого действия раскрыты
    bool enabled(Do d) const;
    QString label(Do d) const;
    void hover(const QPoint& pos);
    void pick();                                 // сменились файлы: какого они вида и что для них выбирали
    void setPanel(Do d);
    void fit();
    FileWork::Job job() const { return FileWork::job(m_panel == Do::Shrink ? FileWork::Act::Shrink : FileWork::Act::Convert, m_pref, m_kind); }
    Sum sum() const;
    QString outcome(const Sum& s) const;         // «18 МБ → до 4,5 МБ»
    void savePref();
    void run(const Opt& o);
    void slide(int x);
    qint64 biggest() const;
    QRect slideRect() const;

    QList<File> m_files;
    bool m_removable = true;
    QString m_sel;                               // путь; пусто — все
    int m_scroll = 0;
    int m_hovRow = -1, m_hovTile = -1, m_pressRow = -1, m_pressTile = -1;
    bool m_hovCross = false, m_pressCross = false, m_busy = false, m_error = false, m_sliding = false, m_demo = false;
    bool m_again = false, m_moving = false;       // нажали на уже выбранный файл; тащат само окошко
    QPoint m_pressPos;
    QString m_note;
    Do m_panel = Do::Open;                       // Convert или Shrink — раскрыты их настройки
    FileWork::Kind m_kind = FileWork::Kind::Other;
    FileWork::Pref m_pref;
    QList<Opt> m_opts;
    Opt m_hovOpt, m_pressOpt;
    QLineEdit* m_own = nullptr;                  // «Свой»: предел в МБ
    bool m_ownBad = false;
    int m_permille = 0;
    QHash<QString, MediaWork::Info> m_info;
};
