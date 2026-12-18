#pragma once

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QProcess>
#include <QTimer>

class Lane : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString question MEMBER question NOTIFY changed)
    Q_PROPERTY(QString preview MEMBER preview NOTIFY changed)
    Q_PROPERTY(QString problem MEMBER problem NOTIFY changed)
    Q_PROPERTY(QString task MEMBER task NOTIFY edited)
    Q_PROPERTY(QString draft MEMBER draft NOTIFY edited)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool paused MEMBER paused NOTIFY changed)

public:
    explicit Lane(QString id) : name(id) {}
    QString name, question, preview, problem, task, draft;
    bool paused = false;
    bool busy() const { return thinking || !lines.isEmpty(); }
    QString state() const;
    Q_INVOKABLE void pause();
    Q_INVOKABLE void copy() const;
    void acceptPlan(const QJsonObject &result);
    void generate(QNetworkAccessManager &network, const QString &message);
    void pump();
    void receive(const QJsonObject &event);
    void fail(const QString &message);
    bool ready = false;

signals:
    void changed();
    void edited();
    void send(QString text);
    void append(QString text);

private:
    QStringList lines;
    QString followup;
    quint64 generation = 0;
    bool thinking = false;
    bool typing = false;
};

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(Lane *alpha READ first CONSTANT)
    Q_PROPERTY(Lane *beta READ second CONSTANT)
    Q_PROPERTY(QString warning MEMBER warning NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
public:
    explicit Backend(QObject *parent = nullptr);
    ~Backend() override;
    Lane *first() { return &alpha; }
    Lane *second() { return &beta; }
    bool ready() const { return alpha.ready; }
    Q_INVOKABLE bool submit(QString target, QString message);
    Q_INVOKABLE void start();
    Q_INVOKABLE void save();
    Lane alpha{"alpha"}, beta{"beta"};
    QString warning;

signals:
    void changed();

private:
    void launch();
    void failed(const QString &detail);
    QNetworkAccessManager network;
    QProcess desktop;
    QTimer debounce;
    QString file;
};
