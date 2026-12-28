#pragma once
#include <QDateTime>
#include <QImage>
#include <QList>
#include <QWidget>

class RecentPlate;

// Одна плашка ряда «Недавнее»
struct RecentItem
{
    enum Kind { File, Folder, Picture, Video, Audio };
    QString name;
    QString path;
    QString program;      // «After Effects», «PowerPoint»; пусто — по расширению
    Kind kind = File;
    QDateTime used;
    QImage icon;
};

// Ряд «Недавнее» внизу меню: до пяти последних файлов и папок. Источники — «Недавние» Windows и проекты
// Unreal / After Effects. Всё чтение — в фоне; пока ряд выключен в настройках, виджета и чтения нет вовсе.
class RecentRow : public QWidget
{
    Q_OBJECT
public:
    static constexpr int Max = 5;
    static constexpr int Height = 64;   // подпись и плашки

    explicit RecentRow(QWidget* parent = nullptr);

    void refresh();                                // перечитать в фоне
    int count() const { return int(m_items.size()); }
    bool ready() const { return m_ready; }         // чтение прошло: пусто — значит, недавнего и правда нет
    int shownCount() const;                        // сколько плашек помещается по ширине
    void setFake(const QList<RecentItem>& items);  // снимки и проверки: чтение отключается
    static void blockReading();                    // --render и проверки: настоящие файлы не читать
    static QList<RecentItem> demoItems();          // выдуманные файлы

signals:
    void itemsChanged();
    void launched();
    void notFound(const QString& name);
    void removeRequested();                        // «Убрать «Недавнее»»
    void busyChanged(bool busy);

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;

private:
    void apply();                                  // локальные + сетевые → плашки
    void setItems(const QList<RecentItem>& items);
    void layoutPlates();
    void open(int i);
    void menu(int i, const QPoint& globalPos);     // i < 0 — мимо плашек

    QList<RecentItem> m_items, m_local, m_remote;
    QList<RecentPlate*> m_plates;
    bool m_loading = false;
    bool m_fake = false;
    bool m_ready = false;
};
