#pragma once

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QTimer>
#include <functional>

class Lane : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString provider MEMBER provider NOTIFY changed)
    Q_PROPERTY(int budget MEMBER budget NOTIFY changed)
    Q_PROPERTY(QString approval MEMBER approval NOTIFY changed)
    Q_PROPERTY(QString app READ application NOTIFY changed)
    Q_PROPERTY(bool choosing READ choosing NOTIFY changed)
    Q_PROPERTY(QString screen MEMBER screen NOTIFY screenChanged)
    Q_PROPERTY(QString report MEMBER report NOTIFY changed)
    Q_PROPERTY(bool joined MEMBER joined NOTIFY changed)
    Q_PROPERTY(QString name MEMBER name NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString question MEMBER question NOTIFY changed)
    Q_PROPERTY(QString preview MEMBER preview NOTIFY previewChanged)
    Q_PROPERTY(QString problem MEMBER problem NOTIFY changed)
    Q_PROPERTY(QString task MEMBER task NOTIFY edited)
    Q_PROPERTY(QString draft MEMBER draft NOTIFY edited)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool paused MEMBER paused NOTIFY changed)
    Q_PROPERTY(bool running MEMBER running NOTIFY changed)
    Q_PROPERTY(bool waiting READ waiting NOTIFY changed)

public:
    explicit Lane(QString title, QObject *parent = nullptr);
    ~Lane() override;
    QString application() const { return app; }
    bool choosing() const { return pending && !desktop; }
    QString screen, report, folderId;
    QString provider = "Local", approval;
    int budget = 100, approvalId = 0;
    Q_INVOKABLE void confirm(bool allow);
    Q_INVOKABLE void view(bool active);
    bool joined = false;
    QString name, question, preview, problem, task, draft;
    bool paused = false;
    bool running = false;
    bool busy() const { return pending || !lines.isEmpty(); }
    bool waiting() const { return !approval.isEmpty() || (!busy() && !question.isEmpty()); }
    QString state() const;
    Q_INVOKABLE void input(const QJsonObject &event);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void showFolder();
    QString folder() const;
    Q_INVOKABLE void copy() const;
    void acceptPlan(const QJsonObject &result);
    void receive(const QJsonObject &event);
    QJsonObject snapshot() const;
    void restore(const QJsonObject &data);

signals:
    void changed();
    void screenChanged();
    void previewChanged();
    void edited();
    void append(QString text);

private:
    friend class Backend;
    void activate(QNetworkAccessManager &network, const QString &program);
    void listApps(QNetworkAccessManager &network, const QString &program, QJsonArray chat);
    void openDesktop(QNetworkAccessManager &network, const QString &program, const QString &id = {});
    void chat(QNetworkAccessManager &network, QJsonArray messages, const QJsonObject &options,
              std::function<void(const QJsonObject &)> accept);
    void askModel(QNetworkAccessManager &network, const QString &system, const QJsonObject &context,
                  const QJsonObject &schema, std::function<void(const QJsonObject &)> accept);
    void computerEvent(const QJsonObject &event);
    void generate(QNetworkAccessManager &network);
    void pump();
    void fail(const QString &message);
    void release();
    void sleep();
    QString app = "Draft";
    QStringList lines;
    QString followup, instruction;
    QProcess *discovery = nullptr;
    QProcess *desktop = nullptr;
    QNetworkReply *reply = nullptr;
    QTimer watchdog;
    bool pending = false;
    bool ready = false;
    bool typing = false;
};

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QList<Lane *> lanes READ lanes NOTIFY listChanged)
    Q_PROPERTY(QList<Lane *> inbox READ inbox NOTIFY inboxChanged)
    Q_PROPERTY(Lane *selected READ selected NOTIFY selectedChanged)
    Q_PROPERTY(QString warning MEMBER warning NOTIFY changed)
    Q_PROPERTY(QString feedback MEMBER feedback NOTIFY changed)
    Q_PROPERTY(bool recording MEMBER recording NOTIFY changed)
    Q_PROPERTY(bool transcribing MEMBER transcribing NOTIFY changed)
    Q_PROPERTY(int active READ active NOTIFY changed)
    Q_PROPERTY(int queued READ queued NOTIFY changed)
    Q_PROPERTY(int capacity MEMBER capacity NOTIFY changed)
public:
    explicit Backend(QObject *parent = nullptr, const QString &program = {},
                     QNetworkAccessManager *model = nullptr);
    ~Backend() override;
    QList<Lane *> lanes() const { return workspaces; }
    QList<Lane *> inbox() const { return questions; }
    Lane *selected() const { return current; }
    int active() const;
    int queued() const { return queue.size(); }
    Q_INVOKABLE bool create(QString name, QString task = {});
    Q_INVOKABLE void examples();
    Q_INVOKABLE bool rename(Lane *lane, QString name);
    Q_INVOKABLE void remove(Lane *lane);
    Q_INVOKABLE void select(Lane *lane);
    Q_INVOKABLE bool submit(QString target, QString message);
    Q_INVOKABLE void start();
    Q_INVOKABLE void save();
    Q_INVOKABLE void dictate();

signals:
    void changed();
    void transcript(QString text);
    void listChanged();
    void inboxChanged();
    void selectedChanged();

private:
    void observe(Lane *lane);
    bool enqueue(Lane *lane, const QString &message);
    void schedule();
    int availableSlots() const;
    void dispatch();
    void load();
    Lane *find(const QString &name) const;
    bool reject(const QString &message);
    QString file, sandbox, warning, feedback;
    QList<Lane *> workspaces, questions, queue;
    Lane *current = nullptr;
    int capacity = 0;
    bool writable = true;
    QNetworkAccessManager *network;
    QTimer debounce, scheduler;
    QProcess *voice = nullptr;
    bool recording = false, transcribing = false;
};
