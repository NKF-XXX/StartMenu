#include "FileSearch.h"
#include "Settings.h"
#include "Shell.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QSet>
#include <QTimeZone>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

#define DBINITCONSTANTS   // GUID-ы OLE DB — прямо из заголовка
#include <windows.h>
#include <objbase.h>
#include <oledb.h>
#include <oledberr.h>
#include <msdasc.h>
#include <shellapi.h>
#include <shlobj.h>
#include <searchapi.h>
#include <commoncontrols.h>

namespace
{
    constexpr int kPauseMs = 120;                 // пауза после последней буквы
    constexpr qint64 kRetryMs = 60 * 1000;        // после ошибки не чаще раза в минуту
    constexpr int kIdleCloseMs = 20 * 1000;       // без запросов соединение не держим
    constexpr int kAnyLimit = 200;                // сколько строк брать по «содержит»

    template <typename T>
    void drop(T*& p)
    {
        if (p)
            p->Release();
        p = nullptr;
    }

    bool queryRunning()
    {
        const SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
        if (!manager)
            return false;
        bool running = false;
        if (const SC_HANDLE service = OpenServiceW(manager, L"WSearch", SERVICE_QUERY_STATUS))
        {
            SERVICE_STATUS status = {};
            running = QueryServiceStatus(service, &status) && status.dwCurrentState == SERVICE_RUNNING;
            CloseServiceHandle(service);
        }
        CloseServiceHandle(manager);
        return running;
    }

    // Строка ответа индекса: раскладка для привязки OLE DB
    struct Row
    {
        DBSTATUS status[5];
        DBLENGTH length[5];
        wchar_t url[2048];
        wchar_t name[520];
        DBTIMESTAMP modified;
        LONGLONG size;
        ULONG attributes;
    };

    class IndexSource final : public FileSearch::Source
    {
    public:
        ~IndexSource() override { close(); }

        bool find(const QString& query, int limit, const std::function<bool()>& stale, QList<FileSearch::Hit>& out) override
        {
            using FileSearch::Part;
            if (!m_session && !open())
            {
                close();
                return false;
            }
            QList<FileSearch::Hit> all;
            // Сначала имена, начинающиеся с запроса: среди «содержит» старые из них могли бы потеряться
            if (run(FileSearch::sql(query, Part::Starts, limit * 2), all) < 0)
                return false;
            if (!stale() && FileSearch::arranged(all, query, limit).size() < limit)
            {
                const int rows = run(FileSearch::sql(query, Part::Contains, kAnyLimit), all);
                if (rows < 0)
                    return false;
                // Ответ обрезан — совпадения с начала слова добираем отдельно
                if (rows >= kAnyLimit && !stale() && run(FileSearch::sql(query, Part::Words, limit * 2), all) < 0)
                    return false;
            }
            out = FileSearch::arranged(all, query, limit);
            m_unmatched = int(std::count_if(all.begin(), all.end(),
                                            [&query](const FileSearch::Hit& h) { return FileSearch::rank(h.name, query) > 2; }));
            return true;
        }

        int unmatched() const override { return m_unmatched; }

        void close() override
        {
            drop(m_session);
            if (m_init)
                m_init->Uninitialize();
            drop(m_init);
        }

    private:
        bool open()
        {
            if (!queryRunning())
                return false;
            IDataInitialize* factory = nullptr;
            if (FAILED(CoCreateInstance(__uuidof(MSDAINITIALIZE), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IDataInitialize),
                                        reinterpret_cast<void**>(&factory))))
                return false;
            wchar_t connection[] = L"Provider=Search.CollatorDSO;Extended Properties='Application=Windows';";
            IUnknown* source = nullptr;
            HRESULT hr = factory->GetDataSource(nullptr, CLSCTX_INPROC_SERVER, connection, __uuidof(IDBInitialize), &source);
            factory->Release();
            if (FAILED(hr))
                return false;
            m_init = static_cast<IDBInitialize*>(source);
            if (FAILED(m_init->Initialize()))
                return false;
            IDBCreateSession* sessions = nullptr;
            if (FAILED(m_init->QueryInterface(__uuidof(IDBCreateSession), reinterpret_cast<void**>(&sessions))))
                return false;
            IUnknown* session = nullptr;
            hr = sessions->CreateSession(nullptr, __uuidof(IDBCreateCommand), &session);
            sessions->Release();
            if (FAILED(hr))
                return false;
            m_session = static_cast<IDBCreateCommand*>(session);
            return true;
        }

        // Выполнить запрос и добавить строки; сколько строк вернул индекс, -1 — ошибка (соединение закрыто)
        int run(const QString& sql, QList<FileSearch::Hit>& out)
        {
            ICommandText* command = nullptr;
            IRowset* rows = nullptr;
            int total = -1;

            IUnknown* unknown = nullptr;
            if (SUCCEEDED(m_session->CreateCommand(nullptr, __uuidof(ICommandText), &unknown)))
                command = static_cast<ICommandText*>(unknown);
            const std::wstring text = sql.toStdWString();
            if (command && SUCCEEDED(command->SetCommandText(DBGUID_DEFAULT, text.c_str())))
            {
                unknown = nullptr;
                if (SUCCEEDED(command->Execute(nullptr, __uuidof(IRowset), nullptr, nullptr, &unknown)) && unknown)
                    rows = static_cast<IRowset*>(unknown);
            }
            if (rows)
                total = readRows(rows, out);
            drop(rows);
            drop(command);
            if (total < 0)
                close();
            return total;
        }

        // Пять колонок запроса → файлы; -1 — набор не читается
        static int readRows(IRowset* rows, QList<FileSearch::Hit>& out)
        {
            IAccessor* accessor = nullptr;
            HACCESSOR handle = 0;
            int total = -1;
            if (SUCCEEDED(rows->QueryInterface(__uuidof(IAccessor), reinterpret_cast<void**>(&accessor))))
            {
                DBBINDING bind[5] = {};
                const auto column = [&bind](int i, DBTYPE type, size_t offset, size_t bytes) {
                    bind[i].iOrdinal = DBORDINAL(i + 1);
                    bind[i].obValue = offset;
                    bind[i].obStatus = offsetof(Row, status) + size_t(i) * sizeof(DBSTATUS);
                    bind[i].obLength = offsetof(Row, length) + size_t(i) * sizeof(DBLENGTH);
                    bind[i].dwPart = DBPART_VALUE | DBPART_STATUS | DBPART_LENGTH;
                    bind[i].dwMemOwner = DBMEMOWNER_CLIENTOWNED;
                    bind[i].eParamIO = DBPARAMIO_NOTPARAM;
                    bind[i].cbMaxLen = bytes;
                    bind[i].wType = type;
                };
                column(0, DBTYPE_WSTR, offsetof(Row, url), sizeof(Row::url));
                column(1, DBTYPE_WSTR, offsetof(Row, name), sizeof(Row::name));
                column(2, DBTYPE_DBTIMESTAMP, offsetof(Row, modified), sizeof(Row::modified));
                column(3, DBTYPE_I8, offsetof(Row, size), sizeof(Row::size));
                column(4, DBTYPE_UI4, offsetof(Row, attributes), sizeof(Row::attributes));
                if (SUCCEEDED(accessor->CreateAccessor(DBACCESSOR_ROWDATA, 5, bind, sizeof(Row), &handle, nullptr)))
                    total = read(rows, handle, out);
            }
            if (handle)
                accessor->ReleaseAccessor(handle, nullptr);
            drop(accessor);
            return total;
        }

        static int read(IRowset* rows, HACCESSOR accessor, QList<FileSearch::Hit>& out)
        {
            const auto row = std::make_unique<Row>();
            int total = 0;
            for (;;)
            {
                HROW handles[50];
                HROW* list = handles;
                DBCOUNTITEM got = 0;
                const HRESULT hr = rows->GetNextRows(DB_NULL_HCHAPTER, 0, 50, &got, &list);
                if (FAILED(hr))
                    return -1;
                for (DBCOUNTITEM i = 0; i < got; ++i)
                {
                    if (FAILED(rows->GetData(list[i], accessor, row.get())) || row->status[0] != DBSTATUS_S_OK
                        || row->status[1] != DBSTATUS_S_OK)
                        continue;
                    ++total;
                    const quint32 attributes = row->status[4] == DBSTATUS_S_OK ? row->attributes : 0;
                    FileSearch::Hit hit;
                    hit.path = FileSearch::pathFromUrl(QString::fromWCharArray(row->url));
                    hit.name = QString::fromWCharArray(row->name);
                    if (hit.path.isEmpty() || FileSearch::excluded(hit.path, attributes))
                        continue;
                    hit.dir = attributes & FILE_ATTRIBUTE_DIRECTORY;
                    if (row->status[2] == DBSTATUS_S_OK)
                    {
                        const DBTIMESTAMP& t = row->modified; // в индексе время по Гринвичу
                        hit.modified = QDateTime(QDate(t.year, t.month, t.day), QTime(t.hour, t.minute, t.second), QTimeZone::utc()).toLocalTime();
                    }
                    if (row->status[3] == DBSTATUS_S_OK && !hit.dir)
                        hit.size = row->size;
                    out.append(hit);
                }
                if (got)
                    rows->ReleaseRows(got, list, nullptr, nullptr, nullptr);
                if (hr == DB_S_ENDOFROWSET || !got)
                    return total;
            }
        }

        int m_unmatched = 0;
        IDBInitialize* m_init = nullptr;
        IDBCreateCommand* m_session = nullptr;
    };

    std::shared_ptr<FileSearch::Source> s_source;
    bool s_replaced = false;
    std::atomic<qint64> s_failedAt{0}; // когда источник отказал (мс от запуска), 0 — не отказывал
}

namespace FileSearch
{
bool searchable(const QString& query)
{
    const QString q = query.trimmed();
    if (q.size() < 2)
        return false;
    static const QString never = QStringLiteral("\\/:*?\"<>|");
    for (const QChar c : q)
        if (c.unicode() < 0x20 || never.contains(c))
            return false;
    return true;
}

QString likeEscape(const QString& text)
{
    QString out;
    for (const QChar c : text)
    {
        if (c == QLatin1Char('\''))
            out += QStringLiteral("''");
        else if (c == QLatin1Char('%') || c == QLatin1Char('_') || c == QLatin1Char('[') || c == QLatin1Char('*') || c == QLatin1Char('?'))
            out += QLatin1Char('[') + QString(c) + QLatin1Char(']'); // знак как есть, не подстановка
        else if (c.unicode() >= 0x20)
            out += c;
    }
    return out;
}

QString sql(const QString& query, Part part, int limit)
{
    const QString q = likeEscape(query.trimmed());
    const auto like = [](const QString& pattern) { return QStringLiteral("System.FileName LIKE '") + pattern + QLatin1Char('\''); };
    QString name;
    switch (part)
    {
    case Part::Starts:   name = like(q + QLatin1Char('%')); break;
    case Part::Contains: name = like(QLatin1Char('%') + q + QLatin1Char('%')); break;
    case Part::Words:
    {
        QStringList any;
        for (const char* before : {" ", "[_]", "-", ".", "(", "[[]"})
            any << like(QLatin1Char('%') + QLatin1String(before) + q + QLatin1Char('%'));
        name = QLatin1Char('(') + any.join(QStringLiteral(" OR ")) + QLatin1Char(')');
        break;
    }
    }
    // Текст пользователя подставляется один раз и последним: «%1» внутри него уже ничего не значит
    return QStringLiteral("SELECT TOP %1 System.ItemUrl, System.FileName, System.DateModified, System.Size, System.FileAttributes "
                          "FROM SystemIndex WHERE SCOPE='file:' "
                          "AND NOT System.ItemUrl LIKE '%/AppData/%' AND NOT System.ItemUrl LIKE '%/$Recycle.Bin/%' "
                          "AND NOT System.FileName LIKE '%.lnk' AND ")
               .arg(limit)
           + name + QStringLiteral(" ORDER BY System.DateModified DESC");
}

int rank(const QString& name, const QString& query)
{
    const QString q = query.trimmed();
    if (name.startsWith(q, Qt::CaseInsensitive))
        return 0;
    int at = int(name.indexOf(q, 1, Qt::CaseInsensitive));
    if (at < 0)
        return 3;
    for (; at >= 0; at = int(name.indexOf(q, at + 1, Qt::CaseInsensitive)))
        if (!name[at - 1].isLetterOrNumber())
            return 1;
    return 2;
}

bool excluded(const QString& path, quint32 attributes)
{
    if (attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_TEMPORARY))
        return true;
    const QString p = QDir::fromNativeSeparators(path);
    const QString name = p.section(QLatin1Char('/'), -1);
    if (name.endsWith(QStringLiteral(".lnk"), Qt::CaseInsensitive) || name.endsWith(QStringLiteral(".tmp"), Qt::CaseInsensitive)
        || name.startsWith(QStringLiteral("~$")))
        return true;
    for (const char* dir : {"/AppData/", "/$Recycle.Bin/", "/System Volume Information/", "/ProgramData/", "/Windows/Temp/"})
        if (p.contains(QLatin1String(dir), Qt::CaseInsensitive))
            return true;
    static const QString temp = QDir::fromNativeSeparators(QDir::tempPath()) + QLatin1Char('/');
    return p.startsWith(temp, Qt::CaseInsensitive);
}

QString pathFromUrl(const QString& url)
{
    if (!url.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive))
        return {};   // письма и прочее не из файловой системы
    QString p = url.mid(5);
    p.replace(QLatin1Char('/'), QLatin1Char('\\'));
    return p;
}

QList<Hit> arranged(const QList<Hit>& hits, const QString& query, int limit)
{
    QList<QPair<int, const Hit*>> list;
    QSet<QString> seen;
    for (const Hit& h : hits)
    {
        const int r = rank(h.name, query);
        const QString key = h.path.toLower();
        if (r > 2 || seen.contains(key))
            continue;
        seen.insert(key);
        list.append({r, &h});
    }
    std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first)
            return a.first < b.first;
        if (a.second->modified != b.second->modified)
            return a.second->modified > b.second->modified;
        return a.second->name.compare(b.second->name, Qt::CaseInsensitive) < 0;
    });
    QList<Hit> out;
    for (int i = 0; i < list.size() && i < limit; ++i)
        out.append(*list[i].second);
    return out;
}

bool serviceRunning()
{
    return queryRunning();
}

bool enableService()
{
    // Полный путь: команда идёт с правами администратора
    wchar_t sys[MAX_PATH];
    if (!GetSystemDirectoryW(sys, MAX_PATH))
        return false;
    const std::wstring dir = sys, cmd = dir + L"\\cmd.exe";
    const std::wstring params = L"/c " + dir + L"\\sc.exe config WSearch start= delayed-auto && " + dir + L"\\sc.exe start WSearch";
    SHELLEXECUTEINFOW sei = {sizeof(sei)};
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NO_CONSOLE;
    sei.lpVerb = L"runas";
    sei.lpFile = cmd.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess)
        return false; // отказались в окне UAC
    WaitForSingleObject(sei.hProcess, 30000);
    CloseHandle(sei.hProcess);
    for (int i = 0; i < 40 && !queryRunning(); ++i) // служба поднимается пару секунд
        Sleep(250);
    s_failedAt = 0;
    return queryRunning();
}

namespace
{
    // Каталог индекса; f вызывается только при успехе
    template <typename F>
    int withCatalog(F f)
    {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        int result = -1;
        ISearchManager* manager = nullptr;
        ISearchCatalogManager* catalog = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(CSearchManager), nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&manager)))
            && SUCCEEDED(manager->GetCatalog(L"SystemIndex", &catalog)))
            result = f(catalog);
        drop(catalog);
        drop(manager);
        if (SUCCEEDED(co))
            CoUninitialize();
        return result;
    }
}

int indexAllDrives()
{
    return withCatalog([](ISearchCatalogManager* catalog) {
        ISearchCrawlScopeManager* scope = nullptr;
        if (FAILED(catalog->GetCrawlScopeManager(&scope)))
            return -1;
        int included = 0;
        bool changed = false;
        const DWORD drives = GetLogicalDrives();
        for (int i = 0; i < 26; ++i)
        {
            const std::wstring root = std::wstring(1, wchar_t(L'A' + i)) + L":\\";
            if (!(drives & (1u << i)) || GetDriveTypeW(root.c_str()) != DRIVE_FIXED)
                continue;
            const std::wstring url = L"file:///" + root;
            BOOL in = FALSE;
            if (FAILED(scope->IncludedInCrawlScope(url.c_str(), &in)) || !in)
            {
                // Исключения внутри диска (Windows, AppData, выбор человека) остаются
                changed = SUCCEEDED(scope->AddUserScopeRule(url.c_str(), TRUE, FALSE, 0)) || changed;
                in = FALSE;
                scope->IncludedInCrawlScope(url.c_str(), &in);
            }
            included += in ? 1 : 0;
        }
        const bool saved = !changed || SUCCEEDED(scope->SaveAll());
        scope->Release();
        return saved ? included : -1;
    });
}

int itemsLeft()
{
    return withCatalog([](ISearchCatalogManager* catalog) {
        LONG items = 0, notify = 0, high = 0;
        return SUCCEEDED(catalog->NumberOfItemsToIndex(&items, &notify, &high)) ? int(items + notify + high) : -1;
    });
}

std::shared_ptr<Source> indexSource()
{
    return std::make_shared<IndexSource>();
}

std::shared_ptr<Source> currentSource()
{
    return s_replaced ? s_source : indexSource();
}

void setSource(std::shared_ptr<Source> source)
{
    s_source = std::move(source);
    s_replaced = true;
    s_failedAt = 0;
}

QPixmap typeIcon(const QString& name, bool dir, int logicalSize, qreal dpr)
{
    const int px = qMax(1, qRound(logicalSize * dpr));
    const QString suffix = dir ? QString() : QFileInfo(name).suffix().toLower();
    const QString key = (dir ? QStringLiteral("/") : suffix) + QLatin1Char('|') + QString::number(px);
    static QHash<QString, QPixmap> cache;
    if (const auto it = cache.constFind(key); it != cache.constEnd())
        return *it;

    SHFILEINFOW info = {};
    const std::wstring fake = (dir ? QStringLiteral("folder") : QStringLiteral("file.") + suffix).toStdWString();
    if (!SHGetFileInfoW(fake.c_str(), dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &info, sizeof(info),
                        SHGFI_SYSICONINDEX | SHGFI_USEFILEATTRIBUTES))
        return {};
    const auto load = [&info](int list) {
        QImage img;
        IImageList* images = nullptr;
        if (SUCCEEDED(SHGetImageList(list, __uuidof(IImageList), reinterpret_cast<void**>(&images))))
        {
            HICON icon = nullptr;
            if (SUCCEEDED(images->GetIcon(info.iIcon, ILD_TRANSPARENT, &icon)) && icon)
            {
                img = QImage::fromHICON(icon);
                DestroyIcon(icon);
            }
            images->Release();
        }
        return img;
    };
    QImage img = load(px > 48 ? SHIL_JUMBO : SHIL_EXTRALARGE);
    if (img.width() > 48)
    {
        // У части типов крупного значка нет: в большом холсте лежит маленький в углу
        bool corner = true;
        for (int y = 0; y < img.height() && corner; y += 4)
            for (int x = 0; x < img.width() && corner; x += 4)
                corner = (x < 48 && y < 48) || qAlpha(img.pixel(x, y)) == 0;
        if (corner)
            img = load(SHIL_EXTRALARGE);
    }
    if (img.isNull())
        return {};
    QPixmap pm = QPixmap::fromImage(img.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    pm.setDevicePixelRatio(dpr);
    cache.insert(key, pm);
    return pm;
}

// ---------- фоновый запрос ----------

struct Searcher::Shared
{
    std::mutex lock;
    std::condition_variable wake;
    Searcher* owner = nullptr;      // под замком: спрятали или удалили — null
    QString query;                  // под замком: что искать
    bool has = false, release = false, stop = false;
    std::atomic<quint64> wanted{0}; // номер последнего запроса: ответы со старым выбрасываются
    std::shared_ptr<Source> source;
};

namespace
{
    qint64 uptime()
    {
        return qint64(GetTickCount64());
    }
}

Searcher::Searcher(std::shared_ptr<Source> source, QObject* parent)
    : QObject(parent), m_shared(std::make_shared<Shared>())
{
    m_shared->owner = this;
    m_shared->source = std::move(source);
    m_pause = new QTimer(this);
    m_pause->setSingleShot(true);
    m_pause->setInterval(kPauseMs);
    connect(m_pause, &QTimer::timeout, this, &Searcher::send);
}

Searcher::~Searcher()
{
    // Не ждём поток: даже если запрос застрял, меню закрывается сразу
    {
        const std::lock_guard<std::mutex> g(m_shared->lock);
        m_shared->owner = nullptr;
        m_shared->stop = true;
        ++m_shared->wanted;
    }
    m_shared->wake.notify_one();
}

void Searcher::request(const QString& query)
{
    const QString q = query.trimmed();
    if (!searchable(q) || !m_shared->source || !Settings::get().fileSearch)
    {
        cancel();
        return;
    }
    if (q == m_query)
        return;
    m_query = q;
    m_pending = true;
    ++m_shared->wanted;   // прошлый ответ уже не нужен
    m_pause->start();
}

void Searcher::cancel()
{
    m_pause->stop();
    m_query.clear();
    m_pending = false;
    const std::lock_guard<std::mutex> g(m_shared->lock);
    m_shared->has = false;
    ++m_shared->wanted;
}

void Searcher::release()
{
    cancel();
    {
        const std::lock_guard<std::mutex> g(m_shared->lock);
        m_shared->release = true;
    }
    m_shared->wake.notify_one();
}

void Searcher::send()
{
    {
        const std::lock_guard<std::mutex> g(m_shared->lock);
        m_shared->query = m_query;
        m_shared->has = true;
        m_shared->release = false;
    }
    if (!m_started)
    {
        m_started = true;
        std::thread(&Searcher::work, m_shared).detach();
    }
    m_shared->wake.notify_one();
}

void Searcher::work(std::shared_ptr<Shared> s)
{
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    bool open = false;
    std::unique_lock<std::mutex> g(s->lock);
    for (;;)
    {
        const auto work = [&s] { return s->has || s->release || s->stop; };
        if (!open)
            s->wake.wait(g, work);
        else if (!s->wake.wait_for(g, std::chrono::milliseconds(kIdleCloseMs), work))
            s->release = true;
        if (s->stop)
            break;
        if (s->release && !s->has)
        {
            s->release = false;
            g.unlock();
            s->source->close();
            open = false;
            g.lock();
            continue;
        }
        const QString query = s->query;
        const quint64 number = s->wanted;
        s->has = s->release = false;
        g.unlock();

        QElapsedTimer t;
        t.start();
        QList<Hit> hits;
        const qint64 failed = s_failedAt;
        if (!failed || uptime() - failed >= kRetryMs)
        {
            open = true;
            const bool ok = s->source->find(query, kInFiles, [&s, number] { return s->wanted != number; }, hits);
            s_failedAt = ok ? 0 : uptime();
            // В журнал — только время и число: ни запроса, ни имён
            if (!ok)
                WinShell::log(QStringLiteral("поиск файлов недоступен (%1 мс)").arg(t.elapsed()));
            else if (t.elapsed() > 500)
                WinShell::log(QStringLiteral("поиск файлов: %1 за %2 мс").arg(hits.size()).arg(t.elapsed()));
            if (!ok)
                hits.clear();
        }

        g.lock();
        if (s->owner && s->wanted == number)
        {
            Searcher* owner = s->owner; // под замком владелец жив; отложенный вызов для удалённого Qt выбросит сам
            QMetaObject::invokeMethod(
                owner,
                [owner, s, number, query, hits] {
                    if (s->wanted != number)
                        return;
                    owner->m_pending = false;
                    emit owner->found(query, hits);
                },
                Qt::QueuedConnection);
        }
    }
    g.unlock();
    s->source->close();
    if (com)
        CoUninitialize();
}
}
