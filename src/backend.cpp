#include "backend.h"

#include <QNetworkProxy>
#include <QFileInfo>
#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

namespace {
QByteArray encode(const QJsonObject &object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QString printable(QString text) {
    text.replace(QChar(0x2019), "'").replace(QChar(0x2018), "'");
    text.replace(QChar(0x201c), "\"").replace(QChar(0x201d), "\"");
    text.replace(QChar(0x2014), "-").replace(QChar(0x2013), "-");
    return text.simplified();
}
}

QString Lane::state() const {
    if (!problem.isEmpty()) return tr("Check input");
    if (paused) return typing ? tr("Pausing") : tr("Paused");
    if (thinking) return tr("Thinking");
    if (typing) return tr("Typing");
    if (!lines.isEmpty()) return tr("Starting desktop");
    if (!question.isEmpty()) return tr("Needs you");
    return draft.isEmpty() ? tr("Ready") : tr("Up to date");
}

void Lane::copy() const {
    QGuiApplication::clipboard()->setText(draft);
}

void Lane::pause() {
    if (!busy()) return;
    paused = !paused;
    pump();
}

void Lane::fail(const QString &message) {
    lines.clear();
    followup.clear();
    typing = thinking = paused = false;
    preview.clear();
    problem = message;
    emit changed();
}

void Lane::pump() {
    if (ready && !paused && !typing && !lines.isEmpty()) {
        typing = true;
        emit send(lines.first());
    }
    emit changed();
}

void Lane::receive(const QJsonObject &event) {
    if (!typing || lines.isEmpty()) return;
    if (event.contains("preview")) {
        const auto text = event["preview"].toString();
        if (lines.first().startsWith(text)) preview = text;
        emit changed();
        return;
    }
    preview.clear();
    if (event.contains("error") || event["line"].toString() != lines.first()) {
        fail(tr("Input interrupted. Reopen Deskchoir to retry. %1").arg(event["error"].toString()));
        return;
    }
    typing = false;
    emit append(lines.takeFirst());
    if (lines.isEmpty()) {
        question = followup;
        paused = false;
    }
    pump();
}

void Lane::generate(QNetworkAccessManager &network, const QString &message) {
    if (busy()) return;
    problem.clear();
    thinking = true;
    emit changed();
    const QString system = QStringLiteral(
        "You are one coauthor in a local shared editor. Output JSON only with keys lines and question. "
        "Write 2 or 3 useful, concise NEW paragraphs for the task in lines. Each is a plain printable ASCII "
        "string under 160 characters. Each paragraph must be a statement. Never include questions in lines. Do not repeat the draft. No markdown, no meta commentary. "
        "When a decision is needed, ask one specific short question in question, otherwise use an empty "
        "string. Never claim to have taken external actions. Honor any answer to a previous question.");
    const QJsonObject context{{"task", task}, {"draft", draft.right(6000)}, {"previous_question", question},
                              {"instruction_or_answer", message}};
    const QJsonArray chat{QJsonObject{{"role","system"},{"content",system}},
                          QJsonObject{{"role","user"},{"content",QString::fromUtf8(encode(context))}}};
    const QJsonObject string{{"type","string"}};
    const QJsonObject schema{{"type","object"},{"required",QJsonArray{"lines","question"}},
        {"properties",QJsonObject{{"lines",QJsonObject{{"type","array"},{"items",string},{"maxItems",3}}},
                                   {"question",string}}}};
    QNetworkRequest req(QUrl("http://127.0.0.1:11434/api/chat"));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setTransferTimeout(120000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    auto *reply = network.post(req, encode({{"model","qwen3:8b"},{"messages",chat},{"format",schema},
        {"think",false},{"stream",false},{"options",QJsonObject{{"num_predict",420},{"temperature",0.4}}}}));
    connect(reply, &QNetworkReply::finished, this, [this, reply, id = ++generation] {
        reply->deleteLater();
        if (!thinking || generation != id) return;
        thinking = false;
        if (reply->error() != QNetworkReply::NoError) {
            fail(tr("Check Ollama and qwen3:8b. %1").arg(reply->errorString()));
            return;
        }
        const auto body = QJsonDocument::fromJson(reply->readAll()).object();
        const auto content = body["message"].toObject()["content"].toString();
        const auto result = QJsonDocument::fromJson(content.toUtf8()).object();
        acceptPlan(result);
    });
}

void Lane::acceptPlan(const QJsonObject &result) {
    followup = result["question"].toString().simplified().left(240);
    for (auto v : result["lines"].toArray()) {
        QString text = printable(v.toString());
        if (text.isEmpty()) continue;
        if (text.endsWith('?')) {
            if (followup.isEmpty()) followup = text.left(240);
            continue;
        }
        if (text.size() > 260 || text.contains(QRegularExpression("[^ -~]"))) {
            fail(tr("Only short English paragraphs can be typed. Try a shorter request."));
            return;
        }
        lines << text;
    }
    if (lines.isEmpty() && followup.isEmpty()) {
        fail(tr("Empty model response. Try a more specific request."));
        return;
    }
    if (lines.isEmpty()) paused = false;
    question = lines.isEmpty() ? followup : QString();
    pump();

}

Backend::Backend(QObject *parent) : QObject(parent) {
    network.setProxy(QNetworkProxy::NoProxy);
    alpha.task = tr("Draft a team offsite invitation. Then ask which city.");
    beta.task = tr("Write a half-day offsite agenda. Then ask about start time.");
    const auto dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    file = dir + "/drafts.json";
    QFile input(file);
    if (input.open(QIODevice::ReadOnly)) {
        const auto data = QJsonDocument::fromJson(input.readAll()).object();
        for (Lane *lane : {&alpha, &beta}) {
            auto stored = data[lane->name].toObject();
            lane->draft = stored["draft"].toString();
            lane->task = stored["task"].toString(lane->task);
            lane->question = stored["question"].toString();
        }
    }
    debounce.setSingleShot(true);
    debounce.setInterval(300);
    connect(&debounce, &QTimer::timeout, this, &Backend::save);
    for (Lane *lane : {&alpha, &beta}) {
        connect(lane, &Lane::edited, &debounce, qOverload<>(&QTimer::start));
        connect(lane, &Lane::changed, &debounce, qOverload<>(&QTimer::start));
        connect(lane, &Lane::send, this, [this, lane](const QString &line) {
            desktop.write(encode({{"lane",lane->name},{"text",line}}) + '\n');
        });
    }
    connect(&desktop, &QProcess::readyReadStandardOutput, this, [this] {
        while (desktop.canReadLine()) {
            const auto event = QJsonDocument::fromJson(desktop.readLine()).object();
            if (event["ready"].toBool()) {
                alpha.ready = beta.ready = true;
                alpha.pump();
                beta.pump();
                emit changed();
            } else if (event["lane"] == "alpha") alpha.receive(event);
            else if (event["lane"] == "beta") beta.receive(event);
            else if (event.contains("error")) failed(event["error"].toString());
        }
    });
    connect(&desktop, &QProcess::finished, this, [this] {
        if (warning.isEmpty()) failed(QString::fromUtf8(desktop.readAllStandardError().right(240)));
    });
    connect(&desktop, &QProcess::errorOccurred, this, [this] { failed(desktop.errorString()); });
}

Backend::~Backend() {
    if (debounce.isActive()) save();
    desktop.disconnect(this);
    if (desktop.state() != QProcess::NotRunning) {
        desktop.kill();
        desktop.waitForFinished(2000);
    }
}

void Backend::save() {
    QJsonObject docs;
    for (Lane *lane : {&alpha, &beta})
        docs.insert(lane->name,QJsonObject{{"task",lane->task},{"draft",lane->draft},{"question",lane->question}});
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile out(file);
    auto data = encode(docs);
    if (!out.open(QIODevice::WriteOnly) || !out.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        || out.write(data) != data.size() || !out.commit()) {
        warning = tr("Could not save drafts. %1").arg(out.errorString());
        emit changed();
    }
}

void Backend::failed(const QString &detail) {
    warning = tr("Desktop unavailable. %1").arg(detail);
    alpha.ready = beta.ready = false;
    for (Lane *lane : {&alpha,&beta})
        if (lane->busy()) lane->fail(tr("Desktop stopped"));
    emit changed();
}

void Backend::launch() {
    if (desktop.state() != QProcess::NotRunning) return;
    warning.clear();
    const QDir bin(QCoreApplication::applicationDirPath());
    auto path = bin.absoluteFilePath("../lib/deskchoir/runtime/sandbox");
    if (!QFileInfo::exists(path)) path = bin.absoluteFilePath("../runtime/sandbox");
    desktop.start(path, {});
    emit changed();
}

void Backend::start() {
    for (Lane *lane : {&alpha,&beta}) {
        if (!lane->busy() && lane->question.isEmpty() && !lane->task.trimmed().isEmpty()) {
            launch();
            lane->generate(network, {});
        }
    }
}

bool Backend::submit(QString target, QString message) {
    message = message.trimmed();
    const auto action = QRegularExpression("^(pause|resume) (alpha|beta|both)[.!]?$", QRegularExpression::CaseInsensitiveOption).match(message);
    if (action.hasMatch()) {
        target = action.captured(2).toLower();
        message = action.captured(1);
    }
    const auto prefix = QRegularExpression("^(alpha|beta|both)[:, ]+(.+)$", QRegularExpression::CaseInsensitiveOption).match(message);
    if (prefix.hasMatch()) {
        target = prefix.captured(1).toLower();
        message = prefix.captured(2).trimmed();
    }
    if (message.isEmpty()) return false;
    QList<Lane *> chosen;
    for (Lane *lane : {&alpha, &beta})
        if (lane->name == target || target == "both") chosen << lane;
    if (chosen.isEmpty()) return false;
    const auto control = QRegularExpression("^(pause|resume)[.!]?$", QRegularExpression::CaseInsensitiveOption).match(message);
    if (control.hasMatch()) {
        const bool hold = control.captured(1).compare("pause", Qt::CaseInsensitive) == 0;
        for (Lane *lane : chosen) if (lane->busy() && lane->paused != hold) lane->pause();
        return true;
    }
    for (auto *lane : chosen) if (lane->busy()) return false;
    launch();
    for (auto *lane : chosen) lane->generate(network, message);
    return true;
}
