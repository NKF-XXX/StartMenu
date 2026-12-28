#pragma once
#include <QImage>
#include <QString>
#include <QStringList>
#include <functional>

class QWidget;
struct Item;

// Свои значки программ («Сменить значок…»): один на меню и панель. Плитка — это обычно ярлык, а панель видит
// запущенный exe и его AUMID, поэтому программа описана списком примет. Список — own-icons.json рядом с настройками,
// картинки — наша копия в папке icons: исходный файл можно удалить.
namespace OwnIcons
{
    // Приметы: «path:…|ключи», «id:<AUMID>», «exe:<путь>», «near:<папка>|<имя>» (запускалка рядом с настоящей программой)
    QStringList idsOf(const Item& item);
    QStringList idsOfApp(const QString& exe, const QString& aumid, const QString& pinPath);

    QString fileFor(const QStringList& ids);   // пусто — значок обычный
    QString fileFor(const Item& item);         // то же, приметы запоминаются: зовут при каждой отрисовке
    bool isOwn(const QString& path);           // это наша картинка — читать как файл, а не спрашивать Windows

    // Готовый значок; у гифки ещё и фильм (IconFilm::pack)
    struct Picture
    {
        Picture(const QImage& s = {}, const QImage& f = {}) : still(s), film(f) {}
        QImage still, film;
        bool isNull() const { return still.isNull(); }
    };
    Picture read(const QString& path);         // PNG, JPG, ICO, GIF… → квадрат по размеру соседних значков; пусто — не картинка
    QImage normalized(const QImage& img);
    QList<QImage> normalized(const QList<QImage>& frames, int maxCell); // все кадры — одной рамкой, чтобы картинка не прыгала
    bool set(const QStringList& ids, const Picture& icon);
    bool clear(const QStringList& ids);

    QString pick(QWidget* parent);             // окно выбора картинки: в последней папке, сначала — «Загрузки»
    QString filter();                          // для окна выбора файла
    void setTestDir(const QString& dir);       // самопроверка: не трогать настоящий список
    int rank(const QStringList& a, const QStringList& b); // 0 — разные программы, больше — точнее совпали
}

void runOwnIconsSelfTest(const std::function<void(bool, const char*)>& check);
