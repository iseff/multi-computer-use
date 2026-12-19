#include <QDir>
#include <QStandardPaths>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

// Exercise the actual Ollama request/response handling without a local server.
class FakeModel : public QNetworkAccessManager {
public:
    QList<QJsonObject> results, requests, discoveryRequests;

    QNetworkReply *createRequest(Operation, const QNetworkRequest &, QIODevice *body) override {
        const auto request = QJsonDocument::fromJson(body->readAll()).object();
        QJsonObject message{{"role", "assistant"}};
        if (request.contains("tools")) {
            discoveryRequests << request;
            const QJsonObject fn{{"name", "list_apps"}, {"arguments", QJsonObject{}}};
            message.insert("tool_calls", QJsonArray{QJsonObject{{"function", fn}}});
        } else {
            requests << request;
            const auto result = results.isEmpty() ? QJsonObject{} : results.takeFirst();
            message.insert("content", QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact)));
        }
        const QJsonObject response{{"message", message}};
        const auto url = QUrl::fromEncoded("data:application/json;base64," +
                                           QJsonDocument(response).toJson().toBase64());
        return QNetworkAccessManager::createRequest(GetOperation, QNetworkRequest(url));
    }
};

QString fakeDesktop(const QString &dir) {
    QString path = dir + "/sandbox";
    write(path,R"(#!/usr/bin/python
import json, sys, time
if sys.argv[1:] == ["--list-apps"]:
    print(json.dumps({"web.desktop": "Browser", "spread.desktop": "Calc", "folio.desktop": "Files",
                      "newly-installed.desktop": "Test GUI", "writer.desktop": "Writer"}))
    sys.exit()
print('{"ready":true}',flush=True)
for row in sys.stdin:
    text=json.loads(row)["text"]
    print(json.dumps(dict(preview=text[:1])),flush=True)
    time.sleep(.18)
    print(json.dumps(dict(line=text[:2] if text=="interrupt" else text)),flush=True)
)");
    QFile::setPermissions(path,QFileDevice::ReadOwner|QFileDevice::ExeOwner);
    return path;
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class DeskchoirTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }


    void legacyAndUnlimitedWorkspaces() {
        QTemporaryDir dir;
        qputenv("XDG_DATA_HOME",dir.path().toUtf8());
        const auto data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QVERIFY(QDir().mkpath(data));
        const auto path = data + "/drafts.json";
        QVERIFY(write(path,R"({"alpha":{"draft":"mine","question":"Which?"},"beta":{"task":"Help"}})"));
        Backend backend;
        QCOMPARE(backend.inbox().size(),1);
        QCOMPARE(backend.inbox().first()->draft,QString("mine"));
        QCOMPARE(backend.lanes().last()->task,QString("Help"));
        QVERIFY(QFile::exists(path+".v1"));
        for (int i=0; i<75; ++i) QVERIFY(backend.create("Project "+QString::number(i)));
        QCOMPARE(backend.lanes().size(),77);
        QVERIFY(!backend.create("PROJECT 1"));
        QVERIFY(!backend.create("all"));
        QVERIFY(!backend.create("   "));
        QVERIFY(backend.rename(backend.selected(),"Another one"));
        backend.remove(backend.lanes().at(3));
        backend.save();
        Backend restored;
        QCOMPARE(restored.lanes().size(),76);
        QCOMPARE(restored.selected()->name,QString("Another one"));
        QCOMPARE(restored.inbox().first()->question,QString("Which?"));
    }

    void computerWorkspaces() {
        QTemporaryDir dir;
        qputenv("XDG_DATA_HOME",dir.path().toUtf8());
        Backend backend;
        backend.examples();
        QCOMPARE(backend.queued(), 3);
        auto *flights = backend.lanes()[2];
        auto *calc = backend.lanes()[3];
        auto *files = backend.lanes()[4];
        QVERIFY(flights->choosing() && calc->choosing() && files->choosing());
        QVERIFY(files->folder() != calc->folder());
        QVERIFY(QFile::exists(files->folder() + "/ticket.txt"));
        QVERIFY(backend.rename(files, "Refile"));
        backend.save();
        Backend restored;
        QCOMPARE(restored.queued(), 0);
        QCOMPARE(restored.lanes()[4]->folder(), files->folder());
        QVERIFY(restored.lanes()[4]->paused);
        QVERIFY(restored.lanes()[4]->choosing());
        calc->stop();
        QCOMPARE(backend.queued(), 2);
        QVERIFY(backend.submit("Budget", "New workspace Paper, make a spreadsheet"));
        QVERIFY(backend.selected()->choosing());
    }

    void cloudApprovalAndRouting() {
        QTemporaryDir dir;
        qputenv("XDG_DATA_HOME", dir.path().toUtf8());
        FakeModel model;
        Backend backend(nullptr, fakeDesktop(dir.path()), &model);
        const QString agent = dir.path() + "/agent.py";
        QVERIFY(write(agent, R"(#!/usr/bin/python -u
import json, sys
job = json.loads(input())
assert job["provider"] == "Gemini" and job["budget"] == 40
print(json.dumps(dict(application="App")))
print(json.dumps(dict(approval="Click", id=1)))
assert json.loads(input()) == {"steer": "check the totals"}
print(json.dumps(dict(approval="Type", id=2)))
assert json.loads(input()) == {"confirm": True, "id": 2}
print(json.dumps(dict(done="Approved once")))
sys.stdin.read()
)"));
        QVERIFY(QFile::setPermissions(agent, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        auto *target = backend.lanes().last();
        QCOMPARE(target->provider, "Local");
        target->provider = "Gemini";
        target->budget = 40;
        QVERIFY(backend.submit("Agenda", "run"));
        QTRY_COMPARE(target->approval, "Click");
        QCOMPARE(backend.inbox().size(), 1);
        QVERIFY(!backend.submit("Invitation", "Tell Unknown to delete"));
        QVERIFY(backend.submit("Invitation", "Tell Agenda to check the totals"));
        QTRY_COMPARE(target->approval, "Type");
        target->confirm(true);
        target->confirm(true);
        QTRY_COMPARE(target->report, "Approved once");
        QVERIFY(model.requests.isEmpty());
        QVERIFY(backend.inbox().isEmpty());
        backend.save();
        Backend restored;
        QCOMPARE(restored.lanes().last()->provider, "Gemini");
        QCOMPARE(restored.lanes().last()->budget, 40);
        QVERIFY(restored.inbox().isEmpty());
        QVERIFY(!restored.lanes().last()->busy());
    }

    void chooseBeforeOpening() {
        QTemporaryDir dir;
        qputenv("XDG_DATA_HOME", dir.path().toUtf8());
        FakeModel model;
        Backend backend(nullptr, fakeDesktop(dir.path()), &model);
        const QString agent = dir.path() + "/agent.py";
        QVERIFY(write(agent, R"(#!/usr/bin/python -u
import json, sys
job = json.loads(input())
if job["desktop_id"] == "web.desktop":
    print(json.dumps(dict(question="Which URL?")))
else:
    print(json.dumps(dict(done=job["desktop_id"])))
sys.stdin.read()
)"));
        QVERIFY(QFile::setPermissions(agent, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QVERIFY(backend.create("Trip", "Write a letter"));
        auto *lane = backend.selected();
        lane->task = "Organize train and hotel costs in columns";
        model.results << QJsonObject{{"app", "spread.desktop"}} << QJsonObject{{"app", "folio.desktop"}}
                      << QJsonObject{{"app", "web.desktop"}} << QJsonObject{{"app", "Draft"}}
                      << QJsonObject{{"lines", QJsonArray{"Example text"}}}
                      << QJsonObject{{"app", "Unrecognized"}};
        QVERIFY(backend.submit("Trip", "run"));
        QTRY_COMPARE(lane->report, "spread.desktop");
        QCOMPARE(lane->application(), "Calc");
        const auto request = model.requests.first();
        const auto messages = request["messages"].toArray();
        const auto prompt = messages.at(1).toObject()["content"].toString();
        QCOMPARE(messages.at(3).toObject()["role"].toString(), "tool");
        QCOMPARE(messages.at(3).toObject()["tool_name"].toString(), "list_apps");
        QVERIFY(messages.at(3).toObject()["content"].toString().contains("newly-installed.desktop"));
        QVERIFY(prompt.contains(lane->task));
        const auto options = request["format"].toObject()["properties"].toObject()["app"]
                                 .toObject()["enum"].toArray();
        QVERIFY(options.contains("newly-installed.desktop"));
        QVERIFY(!options.contains("chromium.desktop"));
        QVERIFY(backend.submit("Trip", "Move ticket.txt into Travel"));
        // During a new choice the previous app is only a display value.
        auto saved = lane->snapshot();
        Lane queued("Queued");
        queued.restore(saved);
        QVERIFY(queued.paused && queued.choosing());
        saved["choosing"] = false;
        Lane interrupted("Interrupted");
        interrupted.restore(saved);
        QVERIFY(!interrupted.busy() && !interrupted.problem.isEmpty());
        QTRY_COMPARE(lane->report, "folio.desktop");
        lane->task = "Research flights online";
        QVERIFY(backend.submit("Trip", "run"));
        QTRY_COMPARE(lane->question, "Which URL?");
        QVERIFY(backend.submit("Trip", "Write a note instead"));
        QTRY_COMPARE(lane->draft, "Example text");
        QCOMPARE(lane->application(), "Draft");
        const auto answer = model.requests.at(3)["messages"].toArray().at(1).toObject()["content"].toString();
        QVERIFY(answer.contains("Which URL?") && answer.contains("Write a note instead"));
        QVERIFY(backend.submit("Trip", "run"));
        QTRY_VERIFY(!lane->problem.isEmpty());
        QVERIFY(!lane->running && !lane->busy());
        QCOMPARE(model.requests.size(), 6);
        QCOMPARE(model.discoveryRequests.size(), 5);
        lane->task = "Open the new GUI";
        model.results << QJsonObject{{"app", "newly-installed.desktop"}} << QJsonObject{{"app", "writer.desktop"}};
        QVERIFY(backend.submit("Trip", "run"));
        QTRY_COMPARE(lane->report, "newly-installed.desktop");
        QCOMPARE(lane->application(), "Test GUI");
        lane->task = "open libreoffice and create a press release for deskchoir";
        QVERIFY(backend.submit("Trip", "run"));
        QTRY_COMPARE(lane->report, "writer.desktop");
        QCOMPARE(lane->draft, "Example text");
    }

    void queueSleepsAndResumes() {
        QTemporaryDir dir;
        qputenv("XDG_DATA_HOME",dir.path().toUtf8());
        qputenv("DESKCHOIR_JOBS","1");
        Backend backend(nullptr, fakeDesktop(dir.path()));
        QVERIFY(backend.create("Third"));
        auto lanes=backend.lanes();
        for (auto *lane : lanes)
            lane->acceptPlan({{"lines",QJsonArray{lane->name, "End.", "Where?"}}});
        QCOMPARE(backend.queued(),3);
        QTRY_COMPARE(backend.active(),1);
        QTRY_VERIFY(!lanes[0]->preview.isEmpty());
        QVERIFY(backend.submit("Third","Sleep Invitation"));
        QVERIFY(backend.submit("Third","Pause Third"));
        QTRY_COMPARE(backend.active(),0);
        QCOMPARE(lanes[0]->draft,QString("Invitation"));
        QCOMPARE(lanes[1]->draft,QString("Agenda\n\nEnd."));
        QCOMPARE(lanes[2]->draft,QString());
        QCOMPARE(backend.inbox().size(),1);
        backend.save();
        Backend restored(nullptr,fakeDesktop(dir.path()));
        QCOMPARE(restored.active(),0);
        QCOMPARE(restored.queued(),0);
        QVERIFY(restored.lanes().first()->paused);
        QVERIFY(restored.submit("Agenda","Resume all"));
        QCOMPARE(restored.queued(),2);
        QTRY_COMPARE(restored.inbox().size(),3);
        QCOMPARE(restored.active(),0);
        QCOMPARE(restored.lanes().first()->draft,QString("Invitation\n\nEnd."));
        QCOMPARE(restored.lanes().last()->draft,QString("Third\n\nEnd."));
        qunsetenv("DESKCHOIR_JOBS");
    }

    void drainManyWorkspaces() {
        QTemporaryDir dir;
        qputenv("XDG_DATA_HOME",dir.path().toUtf8());
        qputenv("DESKCHOIR_JOBS","3");
        Backend backend(nullptr,fakeDesktop(dir.path()));
        for (int i=0;i<10;i++) QVERIFY(backend.create("Worker "+QString::number(i)));
        int peak = 0;
        connect(&backend,&Backend::changed,this,[&]{ peak = qMax(peak,backend.active()); });
        for (auto *lane:backend.lanes())
            lane->acceptPlan({{"lines",QJsonArray{lane->name}}});
        QCOMPARE(backend.queued(),12);
        QTRY_VERIFY(backend.queued()==0 && backend.active()==0);
        QCOMPARE(peak,3);
        for (auto *lane:backend.lanes()) QCOMPARE(lane->draft,lane->name);
        qunsetenv("DESKCHOIR_JOBS");
    }

    void failureIsLocal() {
        QTemporaryDir dir;
        qputenv("XDG_DATA_HOME",dir.path().toUtf8());
        Backend backend(nullptr,fakeDesktop(dir.path()));
        auto *bad = backend.lanes().first();
        auto *good = backend.lanes().last();
        bad->acceptPlan({{"lines",QJsonArray{"interrupt", "Later."}}});
        good->acceptPlan({{"lines",QJsonArray{"Done."}}});
        QTRY_VERIFY(!bad->problem.isEmpty());
        QTRY_COMPARE(good->draft,QString("Done."));
        QCOMPARE(bad->draft,QString());
        QCOMPARE(backend.active(),0);
        QCOMPARE(backend.queued(),0);
    }

    void ordinaryAnswersStayPrivate() {
        QTemporaryDir dir;
        qputenv("XDG_DATA_HOME",dir.path().toUtf8());
        Backend backend;
        QVERIFY(backend.submit("Agenda","All attendees can stay for lunch."));
        QCOMPARE(backend.queued(),1);
        QVERIFY(backend.selected() != backend.lanes().last());
        QVERIFY(backend.lanes().last()->busy());
    }

    void voiceTargetsStayIndependent() {
        QTemporaryDir dir;
        qputenv("XDG_DATA_HOME",dir.path().toUtf8());
        Backend backend;
        QVERIFY(backend.submit("Agenda","New workspace Trip"));
        QVERIFY(backend.submit("Trip","New workspace Trip budget"));
        auto *budget = backend.selected();
        QVERIFY(backend.submit("Trip","Pause Trip budget."));
        QVERIFY(budget->paused);
        QVERIFY(!backend.lanes()[2]->paused);
        QVERIFY(backend.submit("Trip", "Agenda, sleep"));
        QVERIFY(backend.lanes()[1]->paused);
        QVERIFY(!backend.submit("Trip","Resume missing"));
        QVERIFY(backend.submit("Trip","Resume all"));
        for (auto *lane : backend.lanes()) QVERIFY(!lane->paused);
        QVERIFY(backend.submit("Trip","Trip budget, use 200"));
        QVERIFY(budget->busy());
        QVERIFY(!backend.lanes()[2]->busy());
        QVERIFY(!backend.submit("all","More suggestions"));
        QCOMPARE(backend.queued(),1);
        QVERIFY(backend.submit("Trip","New workspace Logistics, plan dinner."));
        QCOMPARE(backend.selected()->task,QString("plan dinner"));
        QCOMPARE(backend.queued(),2);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        qputenv("XDG_DATA_HOME", dir.path().toLocal8Bit());
        FakeModel model;
        Backend backend(nullptr, fakeDesktop(dir.path()), &model);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *alpha = item(window->contentItem(), "InvitationEditor");
        auto *beta = item(window->contentItem(), "AgendaEditor");
        auto *cmd = item(window->contentItem(), "command");
        QVERIFY(alpha && beta && cmd);
        alpha->forceActiveFocus();
        for (auto k : {Qt::Key_M, Qt::Key_I, Qt::Key_N, Qt::Key_E}) QTest::keyClick(window, k);
        QTest::keyClick(window, Qt::Key_Left);
        backend.lanes().first()->acceptPlan({{"lines",QJsonArray{"verified"}}});
        QTRY_VERIFY(!backend.lanes().first()->busy());
        QCOMPARE(alpha->property("text").toString(), QString("mine\n\nverified"));
        QCOMPARE(alpha->property("cursorPosition").toInt(), 3);
        QCOMPARE(backend.lanes().first()->draft, QString("mine\n\nverified"));
        QCOMPARE(backend.lanes().last()->draft, QString());
        QTest::keyClick(window, Qt::Key_2, Qt::ControlModifier);
        QTRY_VERIFY(cmd->hasActiveFocus());
        QCOMPARE(window->property("target").toString(), QString("Agenda"));
        QVERIFY(!backend.submit("Invitation", "  "));
        QTest::keyClick(window, Qt::Key_I, Qt::ControlModifier);
        QTRY_VERIFY(window->property("inboxOpen").toBool());
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QTest::qWait(400);
        for (auto k : {Qt::Key_W, Qt::Key_E, Qt::Key_B}) QTest::keyClick(window, k);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.lanes().size(),3);
        QCOMPARE(backend.selected()->name,QString("web"));
        backend.save();
        Backend restored;
        QCOMPARE(restored.lanes().first()->draft, backend.lanes().first()->draft);

        QTest::qWait(500); // Wait for the material dialog exit transition.
        // A GUI worker keeps a finished desktop available. Send an actual Qt
        // key through a joined window and verify the worker receives only that key.
        const QString agent = dir.path() + "/agent.py";
        QVERIFY(write(agent, R"(#!/usr/bin/python -u
import json, sys
job = json.loads(input())
print(json.dumps(dict(done="Ready to join")))
for msg in sys.stdin:
    if "view" in json.loads(msg): continue
    print(json.dumps(dict(done=json.loads(msg)["human"]["text"])))
)"));
        QVERIFY(QFile::setPermissions(agent, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        auto *joined = backend.lanes().first();
        model.results << QJsonObject{{"app", "spread.desktop"}};
        QVERIFY(backend.submit(joined->name, "run"));
        auto showFrame = [joined](Qt::GlobalColor color) {
            QImage image(640, 400, QImage::Format_RGB32);
            image.fill(color);
            QBuffer buffer;
            QVERIFY(buffer.open(QIODevice::WriteOnly));
            QVERIFY(image.save(&buffer, "JPEG"));
            joined->screen = "data:image/jpeg;base64," + QString::fromLatin1(buffer.data().toBase64());
            emit joined->screenChanged();
        };
        showFrame(Qt::white);
        QTRY_COMPARE(joined->report, "Ready to join");
        QVERIFY(joined->running);
        backend.select(joined);
        QTest::keyClick(window, Qt::Key_1, Qt::ControlModifier);
        QTRY_VERIFY(item(window->contentItem(), "InvitationJoin"));
        auto *button = item(window->contentItem(), "InvitationJoin");
        QTRY_VERIFY(button->isVisible());
        QTest::qWait(200);
        QVERIFY(button->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, {}, button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_VERIFY(joined->joined);
        auto *remote = qobject_cast<QQuickWindow *>(QGuiApplication::focusWindow());
        QVERIFY(remote && remote != window);
        auto *tile = item(window->contentItem(), "InvitationDesktop");
        auto *picture = item(remote->contentItem(), "joinedDesktop");
        QVERIFY(tile && picture);
        auto center = [](QQuickItem *view) {
            const auto image = view->window()->grabWindow();
            const auto pos = view->mapToScene(view->boundingRect().center()) * image.devicePixelRatio();
            return image.pixelColor(pos.toPoint());
        };
        QTRY_COMPARE(center(tile), QColor(Qt::white));
        QTRY_COMPARE(center(picture), QColor(Qt::white));
        // Force a render while the asynchronous data URL is still loading.
        showFrame(Qt::black);
        QCOMPARE(center(tile), QColor(Qt::white));
        QCOMPARE(center(picture), QColor(Qt::white));
        QTRY_COMPARE(center(tile), QColor(Qt::black));
        QTRY_COMPARE(center(picture), QColor(Qt::black));
        QTest::keyClick(remote, Qt::Key_X);
        QTRY_COMPARE(joined->report, "x");
        remote->close();
        QTRY_VERIFY(!joined->joined);
        joined->stop();
        QVERIFY(!joined->running);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(DeskchoirTests)
#include "deskchoir_tests.moc"
