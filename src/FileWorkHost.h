#pragma once
#include "WorkFlyouts.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <memory>

// Ход работы с файлами: фоновый поток, проценты, отмена. Одно и то же для полки, островка «Автообработка» и окошка из Проводника.
// Окошко можно закрыть — работа идёт дальше; открыли снова — оно подхватит ход
class FileWorkHost : public QObject
{
    Q_OBJECT
public:
    explicit FileWorkHost(QObject* parent = nullptr);
    ~FileWorkHost() override;                    // незаконченное отменяется
    void attach(ShelfFlyout* fly);
    bool working() const { return m_ctl != nullptr; }
    int permille() const { return m_ctl ? static_cast<int>(m_ctl->permille) : 0; }
    bool start(const FileWork::Job& job, const QStringList& files);
    void cancel();
    // StartMenu.exe --file-work "<путь>": окошко у курсора. Проводник запускает программу на каждый выделенный файл — собираем их в одно окошко
    static int runCommand(int& argc, char** argv, const QString& path);

signals:
    void progress();
    void finished(const FileWork::Result& result);

private:
    void tick();
    QPointer<ShelfFlyout> m_fly;
    std::shared_ptr<MediaWork::Control> m_ctl;
    FileWork::Act m_act = FileWork::Act::Zip;
    QTimer m_tick;
    QElapsedTimer m_clock;
};
