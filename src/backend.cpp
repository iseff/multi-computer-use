#include "backend.h"
#include <QThread>
#include <utility>

#include <QClipboard>
#include <QDir>
#include <QDesktopServices>
#include <QUuid>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkProxy>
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
} // namespace

Lane::Lane(QString title, QObject *parent) : QObject(parent), name(title) {
    folderId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    watchdog.setSingleShot(true);
    connect(&watchdog, &QTimer::timeout, this, [this] { fail(tr("The desktop stopped responding.")); });
}

Lane::~Lane() {
    release();
}

QString Lane::state() const {
    if (paused) return typing ? tr("Finishing paragraph") : tr("Sleeping");
    if (!problem.isEmpty()) return tr("Check input");
    if (!approval.isEmpty()) return tr("Needs you");
    if (busy() && !running) return tr("Queued");
    if (choosing()) return tr("Choosing app");
    if (app != "Draft") {
        if (pending) return screen.isEmpty() ? tr("Starting desktop") : tr("Working");
        if (waiting()) return tr("Needs you");
        if (running) return tr("Desktop open");
        return report.isEmpty() ? tr("Ready") : tr("Finished");
    }
    if (pending) return tr("Thinking");
    if (typing) return tr("Typing");
    if (!lines.isEmpty()) return tr("Starting desktop");
    if (!question.isEmpty()) return tr("Needs you");
    return draft.isEmpty() ? tr("Ready") : tr("Up to date");
}

void Lane::copy() const {
    QGuiApplication::clipboard()->setText(app == "Draft" ? draft : report);
}

QString Lane::folder() const {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/workspaces/" + folderId;
}

void Lane::showFolder() {
    if (QDir().mkpath(folder())) QDesktopServices::openUrl(QUrl::fromLocalFile(folder()));
}

void Lane::input(const QJsonObject &event) {
    if (desktop && app != "Draft" && !screen.isEmpty())
        desktop->write(encode({{"human", event}}) + '\n');
}

void Lane::view(bool active) {
    joined = active;
    if (desktop && app != "Draft")
        desktop->write(encode({{"view", active}}) + '\n');
    emit changed();
}

void Lane::confirm(bool allow) {
    if (!desktop || approval.isEmpty() || paused) return;
    desktop->write(encode({{"confirm", allow}, {"id", approvalId}}) + '\n');
    approval.clear();
    watchdog.start(300000);
    emit changed();
}

void Lane::stop() {
    if (app == "Draft" && !choosing()) return;
    if (pending && !choosing()) report = tr("Stopped. Check any partial results in the folder.");
    pending = paused = false;
    instruction.clear();
    release();
    emit changed();
}

void Lane::computerEvent(const QJsonObject &event) {
    if (event.contains("approval")) {
        approval = event["approval"].toString();
        approvalId = event["id"].toInt();
        watchdog.stop();
        emit changed();
        return;
    }
    if (event.contains("application")) {
        app = event["application"].toString();
        if (app == "Draft") app += " (GUI)";
        emit changed();
        return;
    }
    if (event.contains("frame")) {
        const bool firstFrame = screen.isEmpty();
        screen = "data:image/jpeg;base64," + event["frame"].toString();
        emit screenChanged();
        if (firstFrame) emit changed();
        return;
    }
    if (event.contains("status")) {
        preview = event["status"].toString();
        emit previewChanged();
        if (pending && !paused) watchdog.start(300000);
        return;
    }
    watchdog.stop();
    pending = false;
    approval.clear();
    instruction.clear();
    question = event["question"].toString();
    report = event["done"].toString();
    problem = event["problem"].toString();
    preview.clear();
    emit previewChanged();
    if (screen.isEmpty()) release();
    emit changed();
}

QJsonObject Lane::snapshot() const {
    return {{"name", name},
            {"app", app},
            {"provider", provider},
            {"budget", budget},
            {"folderId", folderId},
            {"report", report},
            {"task", task},
            {"draft", draft},
            {"question", question},
            {"sleeping", paused},
            {"pending", pending},
            {"choosing", choosing()},
            {"instruction", instruction},
            {"lines", QJsonArray::fromStringList(lines)},
            {"followup", followup}};
}

void Lane::restore(const QJsonObject &data) {
    const auto savedProvider = data["provider"].toString();
    if (QStringList{"OpenAI", "Anthropic", "Gemini"}.contains(savedProvider)) provider = savedProvider;
    budget = qBound(20, data["budget"].toInt(100), 500);
    const auto savedApp = data["app"].toString();
    if (!savedApp.isEmpty()) app = savedApp; // Display only. A new run rediscovers launchers.
    const QUuid id(data["folderId"].toString());
    if (!id.isNull()) folderId = id.toString(QUuid::WithoutBraces);
    report = data["report"].toString();
    draft = data["draft"].toString();
    task = data["task"].toString();
    question = data["question"].toString();
    pending = data["pending"].toBool();
    instruction = data["instruction"].toString();
    followup = data["followup"].toString();
    for (auto v : data["lines"].toArray())
        lines << v.toString();
    // A GUI action may already have committed before a crash. Never replay it automatically.
    if (app != "Draft" && pending && !data["choosing"].toBool()) {
        pending = false;
        problem = tr("Interrupted. Check the workspace before running again.");
    }
    // Restore unfinished batches asleep. Opening the app never sends a request.
    paused = data["sleeping"].toBool() || busy();
}

void Lane::sleep() {
    paused = true;
    if (desktop && app != "Draft" && (pending || joined)) {
        watchdog.stop();
        desktop->write("{\"hold\":true}\n");
    } else if (!typing) release();
    emit changed();
}

void Lane::release() {
    approval.clear();
    watchdog.stop();
    if (discovery) {
        auto *old = std::exchange(discovery, nullptr);
        old->disconnect(this);
        old->kill();
        old->deleteLater();
    }
    if (reply) {
        auto *old = std::exchange(reply, nullptr);
        old->abort();
    }
    if (desktop) {
        auto *old = std::exchange(desktop, nullptr);
        old->disconnect(this);
        if (old->state() == QProcess::NotRunning)
            old->deleteLater();
        else {
            connect(old, &QProcess::finished, old, &QProcess::deleteLater);
            if (app == "Draft")
                old->kill();
            else {
                old->closeWriteChannel();
                QTimer::singleShot(1200, old, &QProcess::kill);
            }
        }
    }
    running = ready = typing = false;
    if (!screen.isEmpty()) {
        screen.clear();
        emit screenChanged();
    }
    preview.clear();
    emit previewChanged();
}

void Lane::fail(const QString &message) {
    lines.clear();
    pending = false;
    instruction.clear();
    followup.clear();
    problem = message;
    release();
    emit changed();
}

void Lane::activate(QNetworkAccessManager &network, const QString &program) {
    running = true;
    if (pending && provider != "Local") {
        report.clear();
        question.clear();
        app = provider;
        openDesktop(network, program);
        return;
    }
    // A restored batch of draft paragraphs already has a destination.
    if (!pending) {
        openDesktop(network, program);
        return;
    }

    const QJsonObject context{{"task", task}, {"previous_question", question},
                              {"instruction_or_answer", instruction}};
    const QString system = QStringLiteral(
        "First call list_apps to see which programs are available on this private desktop. "
        "Then select the installed desktop ID that fulfills the request. Respect named applications. "
        "For a suite choose its document-specific component, e.g. Writer for text documents, "
        "Calc for a table. Prefer Chromium for web research and Files for moving files. "
        "Draft is only for plain text replies or notes in Deskchoir, never for a requested application. "
        "Use Unavailable if a requested application is missing. New instructions override the original task.");
    QJsonArray messages{QJsonObject{{"role", "system"}, {"content", system}},
                        QJsonObject{{"role", "user"}, {"content", QString::fromUtf8(encode(context))}}};
    const QJsonObject function{{"name", "list_apps"},
                               {"description", "List installed GUI launchers in this workspace."},
                               {"parameters", QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}}}};
    const QJsonArray tools{QJsonObject{{"type", "function"}, {"function", function}}};
    chat(network, messages, {{"tools", tools}}, [this, &network, program, messages](const QJsonObject &answer) mutable {
        auto calls = answer["tool_calls"].toArray();
        if (calls.size() != 1 || calls.first().toObject()["function"].toObject()["name"] != "list_apps") {
            fail(tr("The model did not request the installed apps. Try again."));
            return;
        }
        messages.append(answer);
        listApps(network, program, messages);
    });
    emit changed();
}

void Lane::listApps(QNetworkAccessManager &network, const QString &program, QJsonArray messages) {
    preview = tr("Checking installed apps");
    emit previewChanged();
    discovery = new QProcess(this);
    connect(discovery, &QProcess::errorOccurred, this, [this] { fail(discovery->errorString()); });
    connect(discovery, &QProcess::finished, this, [this, &network, program, messages](int status) mutable {
        watchdog.stop();
        auto *process = std::exchange(discovery, nullptr);
        process->deleteLater();
        auto catalog = QJsonDocument::fromJson(process->readAllStandardOutput()).object();
        if (status || catalog.isEmpty()) {
            fail(tr("Could not list installed desktop apps."));
            return;
        }
        messages.append(QJsonObject{{"role", "tool"}, {"tool_name", "list_apps"},
                                    {"content", QString::fromUtf8(encode(catalog))}});
        messages.append(QJsonObject{{"role", "user"}, {"content", "Choose the desktop ID now. Return JSON."}});
        auto ids = QJsonArray::fromStringList(catalog.keys());
        ids.append("Draft");
        ids.append("Unavailable");
        const QJsonObject choice{{"type", "string"}, {"enum", ids}};
        const QJsonObject schema{{"type", "object"}, {"required", QJsonArray{"app"}},
                                 {"properties", QJsonObject{{"app", choice}}}};
        preview.clear();
        emit previewChanged();
        chat(network, messages, {{"format", schema}}, [this, &network, program, catalog](const QJsonObject &answer) {
            const auto result = QJsonDocument::fromJson(answer["content"].toString().toUtf8()).object();
            const auto id = result["app"].toString();
            if (id == "Unavailable") {
                fail(tr("The requested app is unavailable on this desktop."));
                return;
            }
            if (id != "Draft" && !catalog.contains(id)) {
                fail(tr("The model did not choose a supported app. Try again."));
                return;
            }
            app = id == "Draft" ? id : catalog[id].toString();
            report.clear();
            if (app != "Draft") question.clear();
            openDesktop(network, program, id);
        });
    });
    watchdog.start(15000);
    discovery->start(program, {"--list-apps"});
}

void Lane::openDesktop(QNetworkAccessManager &network, const QString &program, const QString &id) {
    desktop = new QProcess(this);
    connect(desktop, &QProcess::readyReadStandardOutput, this, [this] {
        while (desktop && desktop->canReadLine()) {
            auto event = QJsonDocument::fromJson(desktop->readLine()).object();
            if (event.isEmpty()) continue; // A D-Bus service may announce itself on stdout.
            if (app != "Draft") {
                computerEvent(event);
            } else if (event["ready"].toBool()) {
                ready = true;
                watchdog.stop();
                pump();
            } else if (!ready && event.contains("error")) {
                fail(tr("Desktop unavailable. %1").arg(event["error"].toString()));
            } else
                receive(event);
        }
    });
    connect(desktop, &QProcess::finished, this, [this] {
        fail(tr("Desktop unavailable. %1").arg(QString::fromUtf8(desktop->readAllStandardError().right(180))));
    });
    connect(desktop, &QProcess::errorOccurred, this,
            [this] { fail(tr("Desktop unavailable. %1").arg(desktop->errorString())); });

    watchdog.start(60000);
    if (app == "Draft") {
        desktop->start(program, {});
        if (pending) generate(network);
    } else {
        if (!QDir().mkpath(folder()) || QFileInfo(folder()).isSymLink()) {
            fail(tr("Cannot open the workspace folder."));
            return;
        }
        desktop->setStandardErrorFile(QProcess::nullDevice());
        desktop->start(QFileInfo(program).dir().filePath("agent.py"), {folder()});
        desktop->write(encode({{"provider", provider}, {"budget", budget}, {"desktop_id", id}, {"task", task}, {"reply", instruction}}) + '\n');
    }
    emit changed();
}

void Lane::pump() {
    if (ready && !paused && !typing && !lines.isEmpty()) {
        typing = true;
        watchdog.start(35000);
        desktop->write(encode({{"text", lines.first()}}) + '\n');
    }
    emit changed();
}

void Lane::receive(const QJsonObject &event) {
    if (!typing || lines.isEmpty()) return;
    if (event.contains("preview")) {
        auto text = event["preview"].toString();
        if (lines.first().startsWith(text)) preview = text;
        emit previewChanged();
        return;
    }
    watchdog.stop();
    preview.clear();
    emit previewChanged();
    if (event.contains("error") || event["line"].toString() != lines.first()) {
        fail(tr("Input interrupted. Check your draft before retrying. %1").arg(event["error"].toString()));
        return;
    }
    typing = false;
    const auto paragraph = lines.takeFirst();
    // Offscreen workspaces have no editor. The stored draft is authoritative.
    if (!draft.isEmpty()) draft += "\n\n";
    draft += paragraph;
    emit append(paragraph);
    emit edited();
    if (lines.isEmpty()) question = std::exchange(followup, {});
    if (lines.isEmpty() || paused) release();
    pump();
}

void Lane::generate(QNetworkAccessManager &network) {
    const QString system = QStringLiteral(
        "You are one coauthor in a local shared editor. Output JSON only with keys lines and question. "
        "Write 2 or 3 useful, concise NEW paragraphs for the task in lines. Each is a plain printable ASCII "
        "string under 160 characters. Each paragraph must be a statement. Never include questions in lines. Do "
        "not repeat the draft. No markdown, no meta commentary. "
        "When a decision is needed, ask one specific short question in question, otherwise use an empty "
        "string. Never claim to have taken external actions. Honor any answer to a previous question.");
    const QJsonObject context{{"task", task},
                              {"draft", draft.right(6000)},
                              {"previous_question", question},
                              {"instruction_or_answer", instruction}};
    const QJsonObject string{{"type", "string"}};
    const QJsonObject schema{
        {"type", "object"},
        {"required", QJsonArray{"lines", "question"}},
        {"properties", QJsonObject{{"lines", QJsonObject{{"type", "array"}, {"items", string}, {"maxItems", 3}}},
                                   {"question", string}}}};
    askModel(network, system, context, schema, [this](const QJsonObject &result) {
        pending = false;
        instruction.clear();
        acceptPlan(result);
    });
}

void Lane::askModel(QNetworkAccessManager &network, const QString &system, const QJsonObject &context,
                    const QJsonObject &schema, std::function<void(const QJsonObject &)> accept) {
    const QJsonArray messages{QJsonObject{{"role", "system"}, {"content", system}},
                          QJsonObject{{"role", "user"}, {"content", QString::fromUtf8(encode(context))}}};
    chat(network, messages, {{"format", schema}}, [accept](const QJsonObject &answer) {
        accept(QJsonDocument::fromJson(answer["content"].toString().toUtf8()).object());
    });
}

void Lane::chat(QNetworkAccessManager &network, QJsonArray messages, const QJsonObject &options,
                std::function<void(const QJsonObject &)> accept) {
    QNetworkRequest req(QUrl("http://127.0.0.1:11434/api/chat"));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setTransferTimeout(240000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    auto body = options;
    body.insert("model", "qwen3:8b");
    body.insert("messages", messages);
    body.insert("think", false);
    body.insert("stream", false);
    body.insert("options", QJsonObject{{"num_predict", choosing() ? 100 : 420},
                                       {"temperature", choosing() ? 0.0 : 0.4}, {"num_thread", 5}});
    reply = network.post(req, encode(body));
    connect(reply, &QNetworkReply::finished, this, [this, response = reply, accept = std::move(accept)] {
        response->deleteLater();
        if (reply != response) return;
        reply = nullptr;
        if (response->error() != QNetworkReply::NoError) {
            fail(tr("Check Ollama and qwen3:8b. %1").arg(response->errorString()));
            return;
        }
        const auto body = QJsonDocument::fromJson(response->readAll()).object();
        accept(body["message"].toObject());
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
    if (lines.isEmpty()) {
        question = std::exchange(followup, {});
        release();
    }
    pump();
}

Backend::Backend(QObject *parent, const QString &program, QNetworkAccessManager *model)
    : QObject(parent), sandbox(program), network(model ? model : new QNetworkAccessManager(this)) {
    network->setProxy(QNetworkProxy::NoProxy);
    if (sandbox.isEmpty()) {
        const QDir bin(QCoreApplication::applicationDirPath());
        sandbox = bin.absoluteFilePath("../lib/deskchoir/runtime/sandbox");
        if (!QFileInfo::exists(sandbox)) sandbox = bin.absoluteFilePath("../runtime/sandbox");
    }
    capacity = availableSlots();
    scheduler.setSingleShot(true);
    connect(&scheduler, &QTimer::timeout, this, &Backend::dispatch);
    debounce.setSingleShot(true);
    debounce.setInterval(300);
    connect(&debounce, &QTimer::timeout, this, &Backend::save);
    file = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/drafts.json";
    load();
}

Backend::~Backend() {
    if (voice) voice->closeWriteChannel();
    if (debounce.isActive()) save();
    for (auto *lane : workspaces) {
        lane->disconnect(this);
        lane->release();
    }
    for (auto *process : findChildren<QProcess *>())
        if (process->state() != QProcess::NotRunning) process->waitForFinished(1500);
}

void Backend::load() {
    QFile input(file);
    QJsonObject data;
    if (input.exists()) {
        if (input.open(QIODevice::ReadOnly)) data = QJsonDocument::fromJson(input.readAll()).object();
        if (data.contains("alpha") || data.contains("beta")) {
            // Keep the last two-workspace document intact before the first write in the new format.
            if (!QFile::exists(file + ".v1") && !QFile::copy(file, file + ".v1")) writable = false;
            for (auto name : {QString("Alpha"), QString("Beta")}) {
                auto *lane = new Lane(name, this);
                lane->restore(data[name.toLower()].toObject());
                observe(lane);
            }
        } else if (data["version"].toInt() == 2 && data["workspaces"].isArray()) {
            for (auto value : data["workspaces"].toArray()) {
                auto item = value.toObject();
                QString name = item["name"].toString();
                if (name.isEmpty() || find(name)) {
                    writable = false;
                    continue;
                }
                auto *lane = new Lane(name, this);
                lane->restore(item);
                observe(lane);
            }
        } else
            writable = false;
    }
    if (!writable) warning = tr("Could not load or back up drafts. Saving is disabled.");
    if (workspaces.isEmpty()) {
        create("Invitation", tr("Draft a team offsite invitation. Then ask which city."));
        create("Agenda", tr("Write a half-day offsite agenda. Then ask about start time."));
    }
    current = find(data["selected"].toString());
    if (!current) current = workspaces.first();
}

void Backend::save() {
    if (!writable) return;
    QJsonArray docs;
    for (auto *lane : workspaces)
        docs.append(lane->snapshot());
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile out(file);
    auto data = encode({{"version", 2}, {"selected", current->name}, {"workspaces", docs}});
    if (!out.open(QIODevice::WriteOnly) || !out.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
        out.write(data) != data.size() || !out.commit()) {
        warning = tr("Could not save drafts. %1").arg(out.errorString());
        emit changed();
    }
}

void Backend::observe(Lane *lane) {
    workspaces << lane;
    if (lane->waiting()) questions << lane;
    connect(lane, &Lane::edited, &debounce, qOverload<>(&QTimer::start));
    connect(lane, &Lane::changed, this, [this, lane] {
        debounce.start();
        if (lane->waiting() != questions.contains(lane)) {
            if (lane->waiting())
                questions.append(lane);
            else
                questions.removeAll(lane);
            emit inboxChanged();
        }
        if (lane->paused || !lane->busy())
            queue.removeAll(lane);
        else if (!lane->running && !queue.contains(lane))
            queue << lane;
        schedule();
        emit changed();
    });
}

void Backend::select(Lane *lane) {
    if (!workspaces.contains(lane) || current == lane) return;
    current = lane;
    debounce.start();
    emit selectedChanged();
}

Lane *Backend::find(const QString &name) const {
    for (Lane *lane : workspaces)
        if (!lane->name.compare(name, Qt::CaseInsensitive)) return lane;
    return nullptr;
}

bool Backend::reject(const QString &message) {
    feedback = message;
    emit changed();
    return false;
}

bool Backend::rename(Lane *lane, QString name) {
    name = name.simplified();
    const auto reserved = QRegularExpression("^(all|both|inbox|pause|sleep|resume|wake|run|start|open|new)$",
                                             QRegularExpression::CaseInsensitiveOption);
    if (name.isEmpty() || name.size() > 48 || name.contains(',') || name.contains(':') ||
        reserved.match(name).hasMatch())
        return reject(tr("Choose a short name without commas, colons or command words."));
    if (auto *other = find(name); other && other != lane)
        return reject(tr("That workspace name is already taken."));
    lane->name = name;
    feedback.clear();
    emit lane->changed();
    return true;
}

bool Backend::create(QString name, QString task) {
    auto *lane = new Lane({}, this);
    if (!rename(lane, name)) {
        delete lane;
        return false;
    }
    lane->task = task.trimmed();
    observe(lane);
    emit listChanged();
    select(lane);
    emit changed();
    return true;
}

void Backend::examples() {
    Lane *first = nullptr;
    auto example = [&](const QString &title, const QString &task, bool addTicket = false) {
        QString name = title;
        for (int i = 2; find(name); ++i) name = title + " " + QString::number(i);
        if (!create(name, task)) return;
        if (!first) first = current;
        if (addTicket) {
            QDir().mkpath(current->folder());
            QFile sample(current->folder() + "/ticket.txt");
            if (!sample.open(QIODevice::NewOnly | QIODevice::WriteOnly)) {
                current->fail(tr("Cannot open the workspace folder."));
                return;
            }
            sample.write("Example itinerary for the Deskchoir demonstration.\n");
        }
        enqueue(current, {});
    };
    example(tr("Flights"), tr("Which airlines fly nonstop between Detroit and Boston according to https://www.flightsfrom.com/DTW-BOS ?"));
    example(tr("Budget"), tr("Create a spreadsheet with Item and Cost columns. Put Train 120 and Hotel 300 on separate rows."));
    example(tr("Documents"), tr("Move ticket.txt into a new Travel folder."), true);
    if (first) select(first);
}

void Backend::remove(Lane *lane) {
    if (workspaces.size() <= 1 || !workspaces.contains(lane) || lane->busy() || lane->joined) return;
    workspaces.removeAll(lane);
    queue.removeAll(lane);
    if (questions.removeAll(lane)) emit inboxChanged();
    if (current == lane) select(workspaces.first());
    lane->disconnect(this);
    emit listChanged();
    lane->deleteLater();
    debounce.start();
    emit changed();
}

int Backend::active() const {
    return std::count_if(workspaces.begin(), workspaces.end(), [](Lane *lane) { return lane->running; });
}

int Backend::availableSlots() const {
    int limit = qEnvironmentVariableIntValue("DESKCHOIR_JOBS");
    if (limit <= 0) limit = qMax(1, QThread::idealThreadCount() / 2);
    // Reserve memory for the host and model. Never evict an in-flight paragraph.
    QFile mem("/proc/meminfo");
    if (mem.open(QIODevice::ReadOnly)) {
        const auto match = QRegularExpression("MemAvailable:\\s+(\\d+)").match(QString::fromUtf8(mem.readAll()));
        if (match.hasMatch()) {
            const qint64 availableMiB = match.captured(1).toLongLong() / 1024;
            const int additional = int(qMax<qint64>(0, availableMiB - 1536) / 768);
            limit = qMin(limit, active() + additional);
        }
    }
    return limit;
}

void Backend::schedule() {
    if (!queue.isEmpty()) scheduler.start(0);
}

void Backend::dispatch() {
    capacity = availableSlots();
    // An open viewer pins a desktop. Reclaim only unjoined, finished workers.
    for (auto *lane : workspaces) {
        if (queue.size() <= capacity - active()) break;
        if (lane->running && !lane->busy() && !lane->joined) {
            lane->release();
            emit lane->changed();
        }
    }
    int free = capacity - active();
    while (!queue.isEmpty() && free-- > 0) {
        auto *lane = queue.takeFirst();
        lane->activate(*network, sandbox);
    }
    // Retry only if memory pressure leaves all queued workers without a slot.
    if (!queue.isEmpty() && active() == 0) scheduler.start(3000);
    emit changed();
}

bool Backend::enqueue(Lane *lane, const QString &message) {
    if (lane->busy() || lane->paused || lane->joined) return false;
    if (lane->running) lane->release();
    lane->problem.clear();
    lane->pending = true;
    lane->instruction = message;
    emit lane->changed();
    return true;
}

void Backend::start() {
    feedback.clear();
    bool started = false;
    for (auto *lane : workspaces)
        if (!lane->waiting() && !lane->task.trimmed().isEmpty()) started |= enqueue(lane, {});
    if (!started) reject(tr("No idle workspace has a task ready."));
}

void Backend::dictate() {
    if (transcribing) return;
    if (recording) {
        voice->write("submit\n");
        recording = false;
        transcribing = true;
        emit changed();
        return;
    }
    if (QStandardPaths::findExecutable("pw-record").isEmpty() ||
        QStandardPaths::findExecutable("superwhisper").isEmpty()) {
        reject(tr("Voice requires PipeWire and Superwhisper."));
        return;
    }
    voice = new QProcess(this);
    feedback.clear();
    recording = true;
    auto *process = voice;
    auto finish = [this, process](int status) {
        if (voice != process) return;
        voice = nullptr;
        recording = transcribing = false;
        auto text = QString::fromUtf8(process->readAllStandardOutput()).simplified();
        process->deleteLater();
        if (status || text.isEmpty()) reject(tr("No transcript. Check your microphone and Superwhisper."));
        else emit transcript(text);
        emit changed();
    };
    connect(process, &QProcess::finished, this, finish);
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) finish(-1);
    });
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process] {
        if (!process->canReadLine() || !process->peek(14).startsWith("transcribing")) return;
        process->readLine();
        recording = false;
        transcribing = true;
        emit changed();
    });
    process->start(QFileInfo(sandbox).dir().filePath("voice.py"), {});
    emit changed();
}

bool Backend::submit(QString target, QString message) {
    message = message.trimmed();
    feedback.clear();
    emit changed();
    if (message.isEmpty()) return false;
    const auto flags = QRegularExpression::CaseInsensitiveOption;
    if (message.startsWith("tell ", Qt::CaseInsensitive)) {
        const auto request = message.mid(5).trimmed();
        Lane *recipient = nullptr;
        for (auto *lane : workspaces)
            if (request.startsWith(lane->name + " to ", Qt::CaseInsensitive)
                && (!recipient || lane->name.size() > recipient->name.size())) recipient = lane;
        if (!recipient) return reject(tr("Unknown workspace. Check its name."));
        message = request.mid(recipient->name.size() + 4).trimmed();
        if (message.isEmpty()) return false;
        if (recipient->desktop && recipient->pending && recipient->app != "Draft") {
            recipient->desktop->write(encode({{"steer", message}}) + '\n');
            feedback = tr("Sent guidance to %1.").arg(recipient->name);
            emit changed();
            return true;
        }
        if (recipient->choosing() && !recipient->paused) {
            recipient->release();
            recipient->instruction = message;
            emit recipient->changed();
            return true;
        }
        if (!enqueue(recipient, message))
            return reject(tr("%1 is busy or asleep. Your message is still here.").arg(recipient->name));
        return true;
    }
    auto add = QRegularExpression("^new workspace (.+?)[.!]?$", flags).match(message);
    if (add.hasMatch()) {
        const auto spec = add.captured(1);
        const auto separator = spec.indexOf(QRegularExpression("[,:]"));
        if (separator < 0) return create(spec);
        const auto task = spec.mid(separator + 1).trimmed();
        if (!create(spec.left(separator), task)) return false;
        if (!task.isEmpty()) enqueue(current, {});
        return true;
    }

    // Resolve explicit named commands before interpreting text as a reply.
    auto action =
        QRegularExpression("^(pause|sleep|wake|resume|start|run|open) (.+?)[.!]?$", flags).match(message);
    auto prefix = QRegularExpression("^([^,:]+)[,:]\\s*(.+)$").match(message);
    if (action.hasMatch() && (find(action.captured(2)) || action.captured(2).toLower() == "all" ||
                              action.captured(2).toLower() == "both")) {
        target = action.captured(2);
        message = action.captured(1);
    } else if (prefix.hasMatch() && (find(prefix.captured(1).trimmed()) || prefix.captured(1).toLower() == "all" ||
                                     prefix.captured(1).toLower() == "both")) {
        target = prefix.captured(1).trimmed();
        message = prefix.captured(2).trimmed();
    } else {
        // Longest match lets "Team trip" coexist with "Team".
        QString match;
        for (auto *lane : workspaces)
            if (lane->name.size() > match.size() && message.startsWith(lane->name + " ", Qt::CaseInsensitive))
                match = lane->name;
        if (!match.isEmpty()) {
            target = match;
            message = message.mid(match.size()).trimmed();
        } else if ((action.hasMatch() && action.captured(1).toLower() != "start") || message.startsWith('@')) {
            return reject(tr("Unknown workspace. Check its name."));
        }
    }
    QList<Lane *> chosen;
    if (target.toLower() == "all" || (target.toLower() == "both" && workspaces.size() == 2))
        chosen = workspaces;
    else if (auto *lane = find(target))
        chosen << lane;
    if (chosen.isEmpty()) return reject(tr("Unknown workspace. Check its name."));
    const auto command = message.toLower().remove(QRegularExpression("[.!]$"));
    if (command == "open" && chosen.size() == 1) {
        select(chosen.first());
        return true;
    }
    if (command == "pause" || command == "sleep" || command == "resume" || command == "wake") {
        for (auto *lane : chosen) {
            if (command == "pause" || command == "sleep")
                lane->sleep();
            else {
                if (lane->desktop && lane->app != "Draft" && lane->paused) {
                    lane->desktop->write("{\"hold\":false}\n");
                    if (lane->pending && lane->approval.isEmpty()) lane->watchdog.start(300000);
                }
                lane->paused = false;
                emit lane->changed();
            }
        }
        return true;
    }
    if (command == "run" || command == "start") {
        if (chosen.size() > 1) {
            start();
            return feedback.isEmpty();
        }
        auto *lane = chosen.first();
        if (lane->task.trimmed().isEmpty()) return reject(tr("Enter a task first."));
        if (lane->waiting()) return reject(tr("Answer the pending question first."));
        message.clear();
    }
    for (auto *lane : chosen)
        if (lane->joined) return reject(tr("Leave the joined desktop before starting another run."));
        else if (lane->busy() || lane->paused)
            return reject(tr("%1 is busy or asleep. Your message is still here.").arg(lane->name));
    for (auto *lane : chosen)
        enqueue(lane, message);
    return true;
}
