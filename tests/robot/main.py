# main.py <project> <tree>: the robot's main.cpp, made from the app's own.
import os, re, sys
here, project, tree = os.path.dirname(os.path.abspath(__file__)), *sys.argv[1:]
s = open(project + '/src/main.cpp').read()
phases = re.findall(r'static void phase(\d+)\(', open(here + '/phases.h').read())
headers = ''.join(f'#include <{h}>\n' for h in ('QJsonDocument', 'QJsonArray', 'QClipboard', 'QStandardPaths', 'QTimer', 'QProcess', 'QMimeData', 'QDir',
                                                'QPainter', 'QNetworkAccessManager', 'QNetworkReply', 'QDesktopServices'))

def put(old, new):
    global s
    assert s.count(old) == 1, old
    s = s.replace(old, new)

put('static int run(', headers + f'''#include "dropbox.h"
#include "onedrive.h"
#include "{here}/driver.h"
#include "{here}/phases.h"
class Browser : public QObject {{ Q_OBJECT // signs in to the test's own OneDrive
public slots: void visit(const QUrl &u) {{ if (qEnvironmentVariableIsSet("NOBROWSER")) return; auto *r = net.get(QNetworkRequest(u)); connect(r, &QNetworkReply::finished, r, &QObject::deleteLater); }}
private: QNetworkAccessManager net; }};
static int run(''')
put('    Shell shell;\n', '''    Browser browser;
    if (const QString f = qEnvironmentVariable("FAKE"); !f.isEmpty()) { OneDrive::endpoints = {f + "/login", f + "/v1.0"}; Dropbox::endpoints = {f + "/authorize", f, f, 0}; for (const char *x : {"http", "https"}) QDesktopServices::setUrlHandler(x, &browser, "visit"); }
    Shell shell;
''')
put('    return app.exec();', '    G = &engine; W = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));\n    QTimer::singleShot(700, &app, [] { const QString p = env("PHASE"); '
    + ' '.join(f'if (p == "{n}") phase{n}();' for n in phases) + ' });\n    return app.exec();')
s += '#include "main.moc"\n'
out = tree + '/src/main.cpp'
if not os.path.exists(out) or open(out).read() != s:
    open(out, 'w').write(s)
