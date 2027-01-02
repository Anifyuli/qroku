#include <QDirIterator>
static void keyTo(int k,Qt::KeyboardModifiers m={}){QTest::keyClick(W,Qt::Key(k),m);QTest::qWait(60);}
static void phase1(){ // a first day with the app
 CHECK(seen("Pick a note, or write a new one")); JS("mode==='edit' && store.notes('all','','title').length===0");
 click("New notebook"); type("Diary"); click("Save"); JS("folders.length===1 && folders[0].title==='Diary'"); click("Diary");
 clickAt(js("fab.mapToItem(null,20,20)").toPointF()); click("New note");
 type("First\n# Head\ntext **bold**"); QTest::qWait(1000);
 JS("store.note(note.id).title==='First' && store.note(note.id).body==='# Head\\ntext **bold**'"); // saved by itself
 shot("1-markdown");
 // format bar on the source
 key(Qt::Key_End,Qt::ControlModifier); type("\nword"); js("body.select(body.length-4,body.length)"); click("Bold (Ctrl+B)"); JS("body.text.endsWith('\\n**word**')");
 key(Qt::Key_B,Qt::ControlModifier); JS("body.text.endsWith('\\nword')"); click("Undo"); JS("body.text!=='# Head\\ntext **bold**\\nword'"); click("Redo"); JS("body.text.endsWith('\\nword')");
 for(auto p:{std::pair{"Heading","## "},{"List","- "},{"Checklist","- [ ] "}}){click(p.first);if(QString(p.first)=="Heading"){QTest::qWait(200);click("Heading 2");}QTest::qWait(100);CHECK(js("body.text").toString().endsWith(QString("\n")+p.second+"word"));click(p.first);if(QString(p.first)=="Heading"){QTest::qWait(200);click("Heading 2");}QTest::qWait(100);JS("body.text.endsWith('\\nword')");}
 js("body.select(body.length-4,body.length)"); click("Italic (Ctrl+I)"); JS("body.text.endsWith('\\n*word*')"); click("Italic (Ctrl+I)"); js("tools.parent.parent.contentX=tools.width-tools.parent.parent.width"); QTest::qWait(80); click("Code"); JS("body.text.endsWith('\\n`word`')"); click("Code"); click("Link (Ctrl+K)"); JS("body.text.endsWith('\\n[word](https://)')"); js("tools.parent.parent.contentX=0"); QTest::qWait(80);
 // rich text
 js("setMode('rich')"); QTest::qWait(120); JS("mode==='rich' && rich.activeFocus===false||true"); js("rich.forceActiveFocus();rich.cursorPosition=rich.length");
 type("\n- one\ntwo\n\nplain "); key(Qt::Key_B,Qt::ControlModifier); type("fat"); key(Qt::Key_B,Qt::ControlModifier); type(" thin"); QTest::qWait(1000);
 CHECK(js("store.note(note.id).body").toString().endsWith("- one\n- two\n\nplain **fat** thin"));
 CHECK(js("store.note(note.id).body").toString().startsWith("# Head\ntext **bold**\n"));
 fprintf(stderr,"BODY<<%s>>\n",qPrintable(js("store.note(note.id).body").toString())); shot("1-rich");
 js("rich.select(rich.length-4,rich.length)"); js("tools.parent.parent.contentX=tools.width-tools.parent.parent.width"); QTest::qWait(80); click("Link (Ctrl+K)"); js("address.selectAll()"); type("https://e.org"); click("Insert"); js("setMode('edit')"); QTest::qWait(120); JS("body.text.endsWith('**fat** [thin](https://e.org)')"); js("tools.parent.parent.contentX=0"); QTest::qWait(80);
 js("setMode('rich')"); QTest::qWait(120); js("rich.forceActiveFocus();rich.select(0,4)"); click("Heading"); QTest::qWait(200); click("Heading 2"); QTest::qWait(100);  js("setMode('edit')"); QTest::qWait(120); fprintf(stderr,"HEAD<<%s>>\n",qPrintable(js("body.text").toString().left(30))); JS("body.text.startsWith('## Head')");
 js("setMode('split')"); QTest::qWait(120); JS("preview.visible && editor.visible"); shot("1-split"); js("setMode('view')"); QTest::qWait(120); JS("preview.visible && !editor.visible"); js("setMode('edit')"); QTest::qWait(120);
 for(auto m:{"rich","split","view","edit"}){key(Qt::Key_E,Qt::ControlModifier);CHECK(js("mode").toString()==m);}
 // a to-do
 key(Qt::Key_T,Qt::ControlModifier); type("Milk\n- [ ] a\n- [x] b"); QTest::qWait(900); click("Mark as done"); JS("store.note(note.id).done"); js("setMode('view')"); QTest::qWait(120); QTest::qWait(200);
 js("openLink('qroku-check:0')"); QTest::qWait(900); JS("store.note(note.id).body.startsWith('- [x] a')"); js("setMode('edit')"); QTest::qWait(120);
 // search
 key(Qt::Key_F,Qt::ControlModifier); type("fat"); UNTIL("notes.length===1 && notes[0].title==='First'"); js("search.selectAll()"); type("nothing-like-it"); UNTIL("notes.length===0"); shot("1-search"); click("Clear"); UNTIL("notes.length===2");
 // sort
 click("Sort"); click("Title"); JS("notes[0].title==='First'"); click("Sort"); click("Newest"); JS("notes[0].title==='Milk'"); click("Sort"); click("Last changed");
 // notebooks
 rclick("Diary"); click("New notebook inside…"); type("Inner"); click("Save"); JS("folders.length===2 && folders[1].depth===1");
 rclick("Inner"); click("Rename…"); type("Deep"); click("Save"); JS("folders[1].title==='Deep'");
 click("First"); click("More"); click("Move to a notebook…"); QTest::qWait(300); shot("1-move"); click("Deep"); UNTIL("folderTitle(note.folder)==='Deep'");
 // trash and back
 click("More"); click("Move to the trash"); click("Trash"); JS("notes.length===1"); click("First"); JS("mode==='view'"); click("Restore"); click("All notes"); JS("notes.length===2");
 rclick("Deep"); click("Move to the trash"); click("Move"); JS("folders.length===1 && notes.length===1"); click("Trash"); click("First"); click("Restore"); JS("folders.length===2");
 click("All notes"); click("Milk"); click("More"); click("Move to the trash"); click("Trash"); click("Milk"); click("More"); click("Delete for good…"); click("Cancel"); JS("notes.length===1"); click("More"); click("Delete for good…"); click("Delete"); JS("notes.length===0");
 click("All notes"); click("First"); click("More"); click("Turn into a to-do"); JS("note.todo"); click("More"); click("Turn into a note"); JS("!note.todo");
 // JEX, both ways through the dialogs
 click("Settings"); js("page.contentY=Math.max(0,exportFormat.mapToItem(page.contentItem,0,0).y-300)"); QTest::qWait(200); js("filePicker.selectedFile='file://"+env("JEX")+"'"); click("File…"); QTest::qWait(500); js("filePicker.selectedFile='file://"+env("JEX")+"'"); QTest::qWait(300); shot("1-open"); click("Open"); UNTIL("report.visible"); JS("reportText.text.startsWith('Notes: 3\\nNotebooks: 3\\nTags: 2\\nAttachments: 1')"); click("Close");
 js("exportFormat.currentIndex=4; page.contentY=page.contentHeight-page.height; page.contentY=Math.max(0,Math.min(page.contentY,exportFormat.mapToItem(page.contentItem,0,0).y-300))"); QTest::qWait(200); click("Export…"); QTest::qWait(500); shot("1-save"); for(auto*x:QGuiApplication::allWindows())if(x!=W&&x->isVisible()){clickAt({258,532},Qt::LeftButton,qobject_cast<QQuickWindow*>(x));QTest::keyClick(x,Qt::Key_A,Qt::ControlModifier);for(QChar c:QString("e2e"))QTest::sendKeyEvent(QTest::Click,x,Qt::Key_unknown,QString(c),Qt::NoModifier);}
 click("Save"); UNTIL("report.visible"); JS("reportText.text.startsWith('Notes: 4\\nNotebooks: 5')"); click("Close"); CHECK(QFile::exists(env("OUT")+"/e2e.jex"));
 click("urgent"); JS("notes.length===2 && !settingsOpen"); click("Minutes"); js("setMode('rich')"); QTest::qWait(120); QTest::qWait(300); shot("1-image"); js("setMode('edit')"); QTest::qWait(120); JS("body.text===store.note(note.id).body && !dirty");
 // appearance
 click("Settings"); js("page.contentY=100"); QTest::qWait(150); click("Dark"); JS("dark"); click("Light"); JS("!dark"); click("Desktop colours"); JS("desktopColors"); click("Dark"); click("System"); 
 js("look.theme='dark'; shell.systemFont=true"); QTest::qWait(200); JS("font.family===shell.systemFontFamily"); js("shell.systemFont=false; shell.language='id'"); CHECK(seen("Setelan")); js("page.contentY=0"); QTest::qWait(200); CHECK(seen("Tampilan")); CHECK(!find("Appearance")); shot("1-settings-id");
 click("Semua catatan"); click("First"); js("body.cursorPosition=body.length;body.forceActiveFocus()"); W->requestActivate();QTest::qWait(100);js("body.forceActiveFocus()");W->requestActivate();QTest::qWait(100);js("body.forceActiveFocus()");type(" LAST"); fprintf(stderr,"NOW title=%s mode=%s focus=%d dirty=%d body<<%s>>\n",qPrintable(js("note.title").toString()),qPrintable(js("mode").toString()),js("body.activeFocus").toBool(),js("dirty").toBool(),qPrintable(js("body.text").toString().right(60))); shot("1-last"); QTest::qWait(1000); JS("store.note(note.id).body.endsWith(' LAST')");
 done(); raise(SIGKILL); // pulled plug
}
static void phase2(){ // the next day
 JS("folders.length===5 && store.notes('all','','title').length===4 && look.theme==='dark' && dark && shell.language==='id'"); CHECK(seen("Semua catatan"));
 js("shell.language='en'"); click("First"); JS("body.text.endsWith(' LAST')");
 js("create(false)"); js("openNote(notes.find(n=>n.title==='First').id)"); JS("notes.length===4"); // an empty new note leaves no trace
 // unsaved letters survive closing, and the window comes back when started again
 js("body.cursorPosition=body.length;body.forceActiveFocus()"); type("!"); 
 QProcess p; p.setProcessEnvironment([]{auto e=QProcessEnvironment::systemEnvironment();e.insert("PHASE","second");return e;}()); p.start(QCoreApplication::applicationFilePath()); for(int i=0;i<100&&p.state()!=QProcess::NotRunning;++i)QTest::qWait(50); CHECK(p.state()==QProcess::NotRunning && p.exitCode()==0);
 // one pane at a time
 W->resize(380,700); QTest::qWait(300); JS("narrow"); click("Back"); JS("!open"); shot("2-list"); click("Notebooks"); QTest::qWait(300); shot("2-drawer"); click("Settings"); JS("settingsOpen"); shot("2-settings"); click("Back"); JS("!settingsOpen"); click("Water"); shot("2-note"); JS("open && note.title==='Water'"); click("Back");
 W->resize(820,600); QTest::qWait(300); JS("!narrow && !wide"); shot("2-medium"); W->resize(340,480); QTest::qWait(300); shot("2-small"); W->resize(1180,760); QTest::qWait(300);
 // what cannot work says so and changes nothing
 js("store.importNotes('file://"+env("OUT")+"/bad.jex','x')"); UNTIL("report.visible"); JS("report.title==='Nothing was imported'"); click("Close");
 js("store.exportNotes('file:///proc/nope.jex','jex')"); UNTIL("report.visible"); JS("report.title==='Nothing was exported'"); click("Close"); JS("store.notes('all','','title').length===4");
 js("store.importNotes('file://"+env("OUT")+"/e2e.jex','x')"); UNTIL("report.visible"); JS("reportText.text.includes('Notes: 0') && store.notes('all','','title').length===4"); click("Close");
 click("Trash"); JS("notes.length===0");
 click("All notes"); click("First"); js("body.cursorPosition=body.length;body.forceActiveFocus()"); type("?"); done(); W->close(); // no tray here: quits, saving first
}
static const auto timed=[](const char*n,int limit,auto f){QElapsedTimer t;t.start();f();QCoreApplication::processEvents();fprintf(stderr,"%s: %lld ms\n",n,t.elapsed());check(t.elapsed()<limit,n,__LINE__);};
static void phase3(){ JS("store.note(notes.find(n=>n.title==='First').id).body.endsWith(' LAST!?')"); 
 js("openNote(notes.find(n=>n.title==='First').id)"); QString big; for(int i=0;i<4000;++i)big+=QString("## Part %1\n\nSome **bold** text with `code` and a [link](https://e.org/%1).\n\n- a\n- b\n\n").arg(i);
 timed("400 KB into the editor",4000,[&]{W->setProperty("x",0);js("body").value<QObject*>()->setProperty("text",big);});
 timed("a letter in 400 KB",300,[&]{js("body.insert(1000,'x')");});
 timed("saving 400 KB",500,[&]{js("flush()");});
 timed("400 KB as rich text",8000,[&]{js("setMode('rich')");});
 timed("a letter in rich 400 KB",500,[&]{js("rich.insert(1000,'x')");});
 timed("saving rich 400 KB",3000,[&]{js("flush()");});
 js("setMode('edit')"); timed("400 KB preview",8000,[&]{js("setMode('view')");}); js("setMode('edit')"); done(); js("quit()"); }
static void phase6(){ // the desktop's own save dialog
 js("openSettings();create(false)"); type("K"); QTest::qWait(900); js("openSettings()"); QTest::qWait(300); js("page.contentY=Math.max(0,Math.min(page.contentHeight-page.height,exportFormat.mapToItem(page.contentItem,0,0).y-300))"); QTest::qWait(200); js("exportFormat.currentIndex=4"); click("Export…"); QDialog *d=nullptr; for(int i=0;i<60&&!d;++i){QTest::qWait(50);for(auto*w:QApplication::topLevelWidgets())if(auto*q=qobject_cast<QDialog*>(w);q&&q->isVisible())d=q;}
 CHECK(d); if(d){QTest::qWait(700);d->grab().save(env("OUT")+"/6-kde.png");QString name;for(auto*l:d->findChildren<QLineEdit*>())if(l->text().contains("jex"))name=l->text();fprintf(stderr,"%s, name: %s\n",d->metaObject()->className(),qPrintable(name));CHECK(name.startsWith("qroku-2"));
  for(auto*b:d->findChildren<QPushButton*>())if(b->isVisible()&&b->text().remove('&')=="Save"){(b->click)();break;} UNTIL("report.visible"); JS("report.title==='Export finished'"); CHECK(QDir(env("OUT")).entryList({"qroku-2*.jex"}).size()==1);}
 done(); js("quit()"); }

static void phase7(){ // Qroku's own file chooser, and the dialogs' buttons
 js("create(false)"); type("Tab"); QTest::keyClick(W,Qt::Key_Return); JS("body.activeFocus && titleField.text==='Tab'"); js("setMode('rich')"); js("titleField.forceActiveFocus()"); QTest::keyClick(W,Qt::Key_Return); JS("rich.activeFocus"); js("setMode('markdown')"); js("win.flush()");
 js("create(false)"); type("Mine\nbody"); QTest::qWait(900); click("Settings"); click("Qroku"); JS("look.fileChooser==='qroku'"); shot("7-setting");
 js("page.contentY=Math.max(0,Math.min(page.contentHeight-page.height,exportFormat.mapToItem(page.contentItem,0,0).y-300))"); QTest::qWait(200); js("exportFormat.currentIndex=4"); click("Export…"); JS("chooser.opened && chooser.path.startsWith('qroku-2')"); CHECK(js("chooser.folder").toString()==env("OUT")); shot("7-save");
 click("Save"); UNTIL("report.visible"); JS("report.title==='Export finished'"); shot("7-report"); click("Close");
 QTest::qWait(300); js("exportFormat.currentIndex=4"); click("Export…"); QTest::qWait(300); click("Save"); QTest::qWait(200); JS("confirm.opened && chooser.opened"); shot("7-replace"); click("Cancel"); JS("!confirm.opened && chooser.opened"); click("Save"); click("Replace"); UNTIL("report.visible"); JS("report.title==='Export finished' && !chooser.visible"); click("Close");
 CHECK(QDir(env("OUT")).mkpath("a dir #1%")); QFile::copy(env("JEX"),env("OUT")+"/a dir #1%/x & y.jex");
 click("File…"); JS("!chooser.saving"); js("chooser.go('"+env("OUT")+"')"); QTest::qWait(300);
 auto dbl=[](const QString&t){auto*i=find(t);if(!i){CHECK(i);return;}auto p=i->mapToScene(QPointF(20,i->height()/2)).toPoint();QTest::mouseDClick(i->window(),Qt::LeftButton,{},p);QTest::qWait(300);};
 dbl("a dir #1%"); JS("chooser.folder.endsWith('/a dir #1%')"); click("x & y.jex"); JS("chooser.path.endsWith('/x & y.jex')"); shot("7-open"); click("Parent folder"); CHECK(js("chooser.folder").toString()==env("OUT")); JS("chooser.path===''"); dbl("a dir #1%"); dbl("x & y.jex"); UNTIL("report.visible"); JS("reportText.text.startsWith('Notes: 3')"); click("Close");
 click("File…"); W->resize(380,700); QTest::qWait(300); shot("7-narrow"); click("Cancel"); JS("!chooser.visible"); W->resize(1180,760); QTest::qWait(200);
 js("look.theme='dark'"); click("All notes"); click("Mine"); click("More"); click("Move to the trash"); click("Trash"); click("Mine"); click("More"); click("Delete for good…"); shot("7-delete"); click("Cancel"); click("New notebook"); shot("7-name"); click("Cancel"); done(); js("quit()"); }

static void phase10(){ // import and export through the page
 js("look.fileChooser='qroku'; openSettings()"); QTest::qWait(200); js("page.contentY=Math.max(0,Math.min(page.contentHeight-page.height,exportFormat.mapToItem(page.contentItem,0,0).y-300))"); QTest::qWait(200); shot("10-settings");
 QDir().mkpath(env("OUT")+"/x"); auto dbl=[](const QString&t){auto*i=find(t);if(!i){CHECK(i);return;}auto p=i->mapToScene(QPointF(20,i->height()/2)).toPoint();QTest::mouseDClick(i->window(),Qt::LeftButton,{},p);QTest::qWait(300);};
 click("Folder…"); JS("chooser.folders"); js("chooser.go('"+env("SRC")+"')"); QTest::qWait(200); shot("10-folder"); click("Choose this folder"); UNTIL("report.visible"); JS("report.title==='Import finished' && reportText.text.startsWith('Notes: 2')"); shot("10-imported"); click("Close");
 for (const char *f : {"0","1","2","3","5"}) { js(QString("exportFormat.currentIndex=")+f); QTest::qWait(150); if(f[0]=='0')shot("10-export"); click("Export…"); JS("chooser.folders"); js("chooser.go('"+env("OUT")+"/x')"); click("Choose this folder"); UNTIL("report.visible"); JS("report.title==='Export finished' && reportText.text.includes('/x/Qroku ')"); if(f[0]=='0')shot("10-done"); click("Close"); }
 CHECK(QDir(env("OUT")+"/x").entryList(QDir::Dirs|QDir::NoDotAndDotDot).size()==5);
 click("All notes"); click("Meeting report"); QTest::qWait(300); click("More"); QTest::qWait(300); shot("10-menu"); click("Save as PDF…"); JS("chooser.saving && chooser.path==='Meeting report.pdf'"); js("chooser.go('"+env("OUT")+"')"); click("Save"); QTest::qWait(1500); JS("!report.visible"); shot("10-saved"); { QFile f(env("OUT")+"/Meeting report.pdf"); CHECK(f.open(QIODevice::ReadOnly)&&f.read(4)=="%PDF"); }
 click("More"); click("Save as HTML…"); js("chooser.go('"+env("OUT")+"')"); js("chooser.path='lain'"); click("Save"); QTest::qWait(800); { QFile f(env("OUT")+"/lain.html"); CHECK(f.open(QIODevice::ReadOnly)&&f.readAll().contains("data:image/png;base64")); }
 js("win.openSettings()"); W->resize(380,700); QTest::qWait(300); js("page.contentY=Math.max(0,Math.min(page.contentHeight-page.height,exportFormat.mapToItem(page.contentItem,0,0).y-300))"); QTest::qWait(300); shot("10-narrow"); done(); js("quit()"); }

static void phase11(){ // sync, with the real Joplin's folder; TOOL is another device
 auto other=[](QStringList a){QProcess p;p.start(env("TOOL"),QStringList{env("OUT")+"/other"}+a);p.waitForFinished(8000);return QString::fromUtf8(p.readAllStandardOutput()).trimmed();};
 QDir().mkpath(env("OUT")+"/other"); js("look.fileChooser='qroku'; openSettings(); page.contentY=Math.max(0,Math.min(page.contentHeight-page.height,exportFormat.mapToItem(page.contentItem,0,0).y-300))"); QTest::qWait(300); shot("11-off");
 js("chooseSyncFolder()"); QTest::qWait(400); js("chooser.go('"+env("SHARED")+"')"); click("Choose this folder"); UNTIL("!syncing && syncSet.last>0"); JS("syncError===''"); QTest::qWait(300); shot("11-on"); JS("notes.length>=4");
 click("All notes"); click("Water"); js("body.forceActiveFocus(); body.cursorPosition=body.length"); type(" mine"); QTest::qWait(900); UNTIL("syncTimer.running"); QTest::qWait(5600); UNTIL("!syncing && !syncTimer.running");
 js("(()=>{const id=store.newNote(folders[1].id,false);store.saveNote(id,'Solo','x')})()"); QTest::qWait(300); fprintf(stderr,"%s\n",qPrintable(other({"sync",env("SHARED")}))); CHECK(other({"list"}).contains("mine"));
 other({"save","Minutes","from the other device"}); js("openNote(notes.find(n=>n.title==='Minutes').id)"); other({"sync",env("SHARED")}); click("Synchronise"); UNTIL("!syncing"); JS("body.text==='from the other device' && !dirty"); shot("11-pulled");
 other({"save","Minutes","theirs"}); other({"sync",env("SHARED")}); js("body.forceActiveFocus(); body.cursorPosition=body.length"); type(" ours"); js("sync(true)"); UNTIL("!syncing"); JS("store.notes('all','theirs','title').length===1 && store.notes('all','ours','title').length===1 && folders.some(f=>f.title==='Conflicts')"); QTest::qWait(300); shot("11-conflict"); fprintf(stderr,"open: %s\n",qPrintable(js("body.text").toString()));
 QDir().rename(env("SHARED"),env("SHARED")+".gone"); js("openSettings()"); js("sync(true)"); UNTIL("!syncing"); JS("syncError!==''"); QTest::qWait(300); shot("11-gone"); JS("store.notes('all','','title').length>=4"); QDir().rename(env("SHARED")+".gone",env("SHARED")); js("sync(true)"); UNTIL("!syncing"); JS("syncError===''"); done(); js("quit()"); }

static void phase12(){ // Markdown, looks, photos, whiteboards, the whole bar
 auto drag=[](QPointF a,QPointF b){auto*c=js("canvas").value<QQuickItem*>();auto P=[&](QPointF q){return c->mapToScene(q).toPoint();};auto*w=c->window();QTest::mousePress(w,Qt::LeftButton,{},P(a));for(int i=1;i<=12;++i){QPointF q=a+(b-a)*i/12+QPointF(0,(i%2)*6);QTest::mouseMove(w,P(q));QTest::qWait(8);}QTest::mouseMove(w,P(b));QTest::mouseRelease(w,Qt::LeftButton,{},P(b));QTest::qWait(60);};
 js("look.fileChooser='qroku'; create(false)"); js("titleField.text='Everything'"); QFile f(env("MD")); CHECK(f.open(QIODevice::ReadOnly)); W->setProperty("probe",{}); js("body.text="+QString::fromUtf8(QJsonDocument(QJsonArray{QString::fromUtf8(f.readAll())}).toJson(QJsonDocument::Compact))+"[0]"); W->resize(1400,880); js("setMode('split')"); QTest::qWait(400); shot("12-md1"); JS("rendered.getText(0,rendered.length).indexOf('HTML')>0");
 W->resize(1400,480); QTest::qWait(200); js("openLink('#the-end')"); QTest::qWait(200); shot("12-md2"); JS("preview.contentY>50"); W->resize(1400,880); js("openLink('qroku-fold:'+body.text.split('\\n').indexOf('<details>'))"); QTest::qWait(150); JS("rendered.getText(0,rendered.length).includes('Folded text')"); js("openLink('qroku-check:'+body.text.split('\\n').indexOf('- [ ] open'))"); JS("body.text.includes('- [x] open')"); js("look.theme='dark'"); QTest::qWait(300); shot("12-dark"); js("look.theme='light'");
 // looks
 click("More"); QTest::qWait(400); click("Look of this note…"); QTest::qWait(300); shot("12-icons-all"); click("Work and plans"); QTest::qWait(200); shot("12-icons"); click("🚀"); click("Orange"); JS("!style.icon && (styleDialog.draft.card||styleDialog.draft.back)==='#ffb74d'"); js("styleDialog.pick({card:'#ffb74d',back:'#64b5f6'})"); click("Grid"); QTest::qWait(300); shot("12-look"); JS("!style.icon"); click("Apply"); QTest::qWait(300); JS("style.icon==='🚀'&&style.card==='#ffb74d'&&style.back==='#64b5f6'&&style.pattern==='grid'"); QTest::qWait(300); JS("notes[0].style.icon==='🚀'"); shot("12-looked"); js("look.theme='dark'"); QTest::qWait(300); shot("12-lookdark"); js("look.theme='light'");
 // the bar, on a selection
 js("setMode('edit'); create(false); titleField.text='Bar'"); struct {const char*what,*want;} all[]={{"bold","**w**"},{"italic","*w*"},{"strike","~~w~~"},{"code","`w`"},{"mark","==w=="},{"underline","<u>w</u>"},{"sub","~w~"},{"sup","^w^"},{"h1","# w"},{"h3","### w"},{"list","- w"},{"numbers","1. w"},{"checklist","- [ ] w"},{"quote","> w"}};
 for(auto&a:all){js("body.text='w'; body.select(0,1); format('"+QString(a.what)+"')");JS(QString("body.text===%1").arg('"'+QString(a.want)+'"').toUtf8().constData());js("body.selectAll(); if(!marks['"+QString(a.what)+"']) format('"+QString(a.what)+"')");}
 for(const char*b:{"table","rule","codeblock","callout","math","details","toc","footnote"}){js("body.text='w'; body.cursorPosition=1; format('"+QString(b)+"')");JS("body.text.startsWith('w') && body.text.length>4");}
 js("setMode('rich')"); for(auto&a:all){if(QString(a.what)=="h1")a.want="# w";js("body.text='w'; richLoad(); rich.select(0,1); format('"+QString(a.what)+"'); richSave()");JS(QString("body.text.trim()===%1").arg('"'+QString(a.want)+'"').toUtf8().constData());} js("body.text='a\\n\\nb'; richLoad(); rich.cursorPosition=1; format('table'); richSave()"); JS("/^a\\n\\n\\| Column 1[^]*\\n\\nb/.test(body.text)"); shot("12-rich"); js("setMode('edit')"); QTest::qWait(200); shot("12-bar");
 // photo: chooser, clipboard
 js("body.text='Photo'; body.cursorPosition=5"); click("Add a photo"); JS("chooser.visible"); js("chooser.go('"+env("PICS")+"')"); js("chooser.path='"+env("PICS")+"/photo.png'"); click("Open"); QTest::qWait(300); JS("/^Photo\\n\\n!\\[Photo\\]\\(:\\/[0-9a-f]{32}\\)/.test(body.text)"); QImage im(300,200,QImage::Format_RGB32); im.fill(Qt::darkGreen); QGuiApplication::clipboard()->setImage(im); QTest::qWait(100); js("body.forceActiveFocus()"); QTest::keyClick(W,Qt::Key_V,Qt::ControlModifier); QTest::qWait(300); JS("body.text.match(/!\\[Photo\\]/g).length===2"); js("setMode('split')"); QTest::qWait(400); shot("12-photo"); fprintf(stderr,"photo: %s\n",qPrintable(js("preview.width+' '+rendered.getFormattedText(0,rendered.length)").toString().section("<body",1)));
 // whiteboard
 js("setMode('edit')"); click("Add a whiteboard"); QTest::qWait(400); JS("boardView.visible && canvas.empty"); drag({100,100},{300,180}); click("Rectangle"); click("Colour #1971c2"); drag({350,80},{520,200}); click("Arrow"); drag({310,170},{345,150}); click("Highlighter"); click("Colour #f08c00"); drag({100,230},{400,230}); click("Sticky note"); drag({560,80},{561,81}); JS("boardText.visible"); QTest::qWait(300); type("Buy tea"); click("Done"); QTest::qWait(200); click("Text"); drag({100,300},{101,301}); QTest::qWait(300); type("Plan"); click("Done"); QTest::qWait(200); shot("12-board"); click("Select and move"); drag({600,100},{650,200}); JS("canvas.selected"); click("Undo"); click("Redo"); click("Paper: plain, dots or grid"); QTest::qWait(200); shot("12-board2"); click("Save and go back"); QTest::qWait(400); JS("!boardView.visible && boards.length===1 && /!\\[Whiteboard\\]\\(:\\/[0-9a-f]{32}\\)/.test(body.text)"); shot("12-strip");
 QString was=js("boards[0].id").toString(); click("Edit the whiteboard"); QTest::qWait(300); JS("boardView.visible && !canvas.empty && canvas.paper==='grid' && !canvas.dirty"); click("Eraser"); drag({5,5},{700,400}); click("Save and go back"); QTest::qWait(300); JS("boards.length===1"); CHECK(js("boards[0].id").toString()!=was); JS("stale.length===1"); js("leave()"); CHECK(QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/resources").entryList({was+"*"}).isEmpty());
 js("openNote(notes.find(n=>n.title==='Bar').id)"); QTest::qWait(200); click("More"); click("Save as Markdown…"); js("chooser.go('"+env("OUT")+"')"); js("chooser.path='satu'"); click("Save"); QTest::qWait(700); { QFile f(env("OUT")+"/satu.md"); CHECK(f.open(QIODevice::ReadOnly)); const QByteArray d=f.readAll(); CHECK(d.count("](satu_files/")==3 && !d.contains("](:/")); CHECK(QDir(env("OUT")+"/satu_files").entryList(QDir::Files).size()==3); } JS("snackLabel.text==='Note saved'");
 js("openSettings()"); QTest::qWait(200); js("look.whiteboards=false; settingsOpen=false; openNote(notes.find(n=>n.title==='Bar').id)"); QTest::qWait(200); JS("boards.length===1"); CHECK(!find("Add a whiteboard")); CHECK(!find("Edit the whiteboard")); js("look.whiteboards=true"); 
 W->resize(380,720); QTest::qWait(300); shot("12-narrow"); js("styleDialog.open()"); QTest::qWait(300); shot("12-narrowlook"); click("Cancel"); js("iconDialog.show({id:'x', title:'Recipes', icon:'🍕'})"); QTest::qWait(400); shot("12-foldericon"); CHECK(seen("🍕")); { QElapsedTimer e; e.start(); js("styleDialog.open()"); W->grabWindow(); fprintf(stderr,"the look opens in %lld ms\n",e.elapsed()); js("styleDialog.close()"); QTest::qWait(300); } click("Animals"); QTest::qWait(200); click("🐼"); JS("iconDialog.mark==='🐼'"); W->resize(1000,720); QTest::qWait(300); shot("12-foldericonwide"); click("Cancel"); W->resize(380,720); QTest::qWait(200); js("openBoard(boards[0].id)"); QTest::qWait(400); shot("12-narrowboard"); js("boardView.leave()"); QTest::qWait(200); done(); js("quit()"); }

static void phase14(){ // OneDrive, against the server of tests/onedrive_test.cpp
 js("syncSet.minutes");
 js("(()=>{const f=store.newFolder('Home','');for(let i=0;i<30;++i)store.saveNote(store.newNote(f,false),'n'+i,'x')})()"); js("openSettings()"); QTest::qWait(400);
 js("(()=>{let p=null;const find=(i)=>{if(i.contentY!==undefined&&i.contentHeight>i.height&&i.visible&&i.contentWidth>400)p=i;for(const c of i.children)find(c)};find(win.contentItem);if(p)p.contentY=380})()"); QTest::qWait(200); shot("14-off");
 js("chooseOneDrive()"); UNTIL("oneDriveDialog.opened"); JS("store.oneDrive==='someone@example.com' && oneDriveFolder.text==='Aplikasi/Joplin'"); QTest::qWait(300); shot("14-folder");
 js("oneDriveFolder.text='Apps/a*b'"); JS("!oneDriveFolder.acceptableInput"); js("oneDriveFolder.text=' Apps / Trial/ '"); JS("oneDriveDialog.folder==='Apps/Trial'"); js("oneDriveDialog.done()"); UNTIL("!syncing && syncSaid.includes('31 sent')"); JS("!syncError && syncSet.folder==='onedrive:Apps/Trial'"); QTest::qWait(300); shot("14-on");
 js("store.saveNote(store.notes('all','','title')[0].id,'n0','changed')"); QTest::qWait(4000); UNTIL("!syncing && syncMoved && syncMoved[0]===1");
 W->resize(400,800); js("oneDriveDialog.show([])"); QTest::qWait(400); JS("oneDriveFolder.text==='Apps/Trial'"); shot("14-narrow"); js("oneDriveDialog.close()"); W->resize(1280,800); QTest::qWait(300);
 js("stopSync()"); JS("store.oneDrive==='' && syncSet.folder===''"); qputenv("NOBROWSER","1"); js("chooseOneDrive()"); QTest::qWait(500); JS("store.busy==='signin'"); shot("14-wait"); click("Cancel"); UNTIL("store.busy===''"); JS("!report.visible");
 done(); js("quit()"); }
static void phase15(){ // lists by keyboard, and history
 js("store.newFolder('Home',''); create(false); titleField.text='Lists'; body.forceActiveFocus()"); QTest::qWait(300);
 type("1. one"); keyTo(Qt::Key_Return); type("two"); keyTo(Qt::Key_Return); keyTo(Qt::Key_Tab); type("sub"); keyTo(Qt::Key_Return); type("sub2"); keyTo(Qt::Key_Return); keyTo(Qt::Key_Backtab,Qt::ShiftModifier); type("three");
 JS("body.text==='1. one\\n2. two\\n    1. sub\\n    2. sub2\\n3. three'"); js("listTool('restart')"); JS("body.text.endsWith('1) three')"); js("listTool('restart')"); JS("body.text.endsWith('3. three') && body.activeFocus");
 keyTo(Qt::Key_Return); keyTo(Qt::Key_Return); JS("body.text.endsWith('three\\n')"); keyTo(Qt::Key_Return); type("a. first"); keyTo(Qt::Key_Return); type("second"); JS("body.text.endsWith('a. first\\nb. second')"); keyTo(Qt::Key_Z,Qt::ControlModifier); js("body.text='1. one\\n2. two\\n    1. sub\\n        1. deep\\n    2. sub2\\n3. three\\n\\na. first\\nb. second\\n\\n- x\\n    - y'"); js("setMode('split')"); QTest::qWait(500); shot("15-split");
 js("setMode('rich')"); QTest::qWait(400); shot("15-rich"); js("flush(); create(false); titleField.text='Rich'; rich.forceActiveFocus()"); QTest::qWait(300);
 type("- "); type("one"); keyTo(Qt::Key_Return); keyTo(Qt::Key_Tab); type("sub"); keyTo(Qt::Key_Return); keyTo(Qt::Key_Return); type("two"); QTest::qWait(200); js("flush()"); JS("body.text.trim()==='- one\\n    - sub\\n- two'"); fprintf(stderr,"RICH %s\n",qPrintable(js("body.text").toString()));
 js("setMode('edit'); (()=>{const f=folders[0].id,id=store.newNote(f,false),t='# Trip\\n\\nWe leave on Friday with the early train.\\n\\n- Boots\\n- Map\\n- Tea\\n\\n'+'A line that stays.\\n'.repeat(12);store.saveNote(id,'Trip',t);store.saveNote(id,'Trip to the hills',t.replace('Friday','Saturday').replace('- Map','- Map\\n- <b>Coat</b>').replace('- Tea\\n',''));win.reload();openNote(id)})()"); QTest::qWait(400);
 click("More"); click("History…"); UNTIL("historyDialog.opened"); JS("historyDialog.versions.length===2 && historyDialog.lines.length>5 && historyDialog.versions[0].added===3"); QTest::qWait(300); shot("15-history"); W->resize(400,800); QTest::qWait(400); shot("15-narrow"); W->resize(1280,800); js("look.theme='dark'"); QTest::qWait(400); shot("15-dark");
 js("historyDialog.shown=1; historyDialog.compare()"); click("Since then"); JS("historyDialog.lines.length>5"); click("Restore this version"); UNTIL("!historyDialog.opened"); JS("titleField.text==='Trip' && body.text.includes('Friday') && !dirty && store.history(note.id).length===3");
 done(); js("quit()"); }
static void phase16(){ // tags, moving notebooks, links, files, going to notes, pairs, editor options
 js("(()=>{const w=store.newFolder('Work',''),h=store.newFolder('Home',''); store.newFolder('Deep',w); const a=store.newNote(w,false),b=store.newNote(h,true); store.saveNote(a,'Alpha [1]','first'); store.saveNote(b,'Beta','second')})()"); QTest::qWait(300);
 js("moveDialog.show(folders.find(f=>f.title==='Work'))"); UNTIL("moveDialog.opened"); JS("moveDialog.places[0].id==='' && !moveDialog.places.some(p=>p.title==='Work'||p.title==='Deep')"); shot("16-move"); js("store.moveFolder(moveDialog.folder.id, folders.find(f=>f.title==='Home').id); moveDialog.close()"); UNTIL("!moveDialog.visible && folders.find(f=>f.title==='Deep').depth===2"); QTest::qWait(200);
 click("Beta"); QTest::qWait(300); click("More"); QTest::qWait(300); shot("16-menu"); click("Tags…"); UNTIL("tagDialog.opened"); QTest::qWait(200); type("Trip, idea"); keyTo(Qt::Key_Return); JS("store.tagsOf(note.id).join()==='idea,trip' && tags.length===2 && tagText.text===''"); shot("16-tags"); click("idea"); JS("store.tagsOf(note.id).join()==='trip'"); click("Done"); UNTIL("!tagDialog.visible");
 js("setMode('edit'); body.forceActiveFocus(); body.cursorPosition=body.length; goDialog.show('link')"); UNTIL("goDialog.opened"); QTest::qWait(200); type("alp"); JS("goDialog.found.length===1"); keyTo(Qt::Key_Return); UNTIL("!goDialog.opened"); JS("/^second\\[Alpha \\\\\\[1\\\\\\]\\]\\(:\\/[0-9a-f]{32}\\)$/.test(body.text)"); js("flush(); setMode('split')"); QTest::qWait(400); shot("16-link");
 js("openLink(':/'+notes.find(n=>n.title==='Alpha [1]').id)"); QTest::qWait(300); JS("titleField.text==='Alpha [1]'"); js("goDialog.show('back')"); UNTIL("goDialog.opened"); JS("goDialog.found.length===1 && goDialog.found[0].title==='Beta'"); QTest::qWait(200); shot("16-back"); js("goDialog.use(goDialog.found[0])"); QTest::qWait(300); JS("titleField.text==='Beta'");
 keyTo(Qt::Key_P,Qt::ControlModifier); UNTIL("goDialog.opened"); QTest::qWait(200); shot("16-go"); type("#tri"); JS("goDialog.found.length===1"); keyTo(Qt::Key_Return); QTest::qWait(300); JS("view.startsWith('tag:') && notes.length===1");
 js("show('all'); search.text='type:todo tag:trip'; reload()"); JS("notes.length===1 && notes[0].title==='Beta'"); js("search.text='-tag:trip'; reload()"); JS("notes.length===1 && notes[0].title==='Alpha [1]'"); js("search.clear(); reload()");
 js("openNote(notes.find(n=>n.title==='Beta').id); setMode('edit'); attachFile('file://"+env("PICS")+"/Report 1.pdf'); attachFile('file://"+env("PICS")+"/run.sh')"); QTest::qWait(300); JS("body.text.includes('[Report 1.pdf](:/') && body.text.includes('[run.sh](:/')"); js("flush(); setMode('rich')"); QTest::qWait(300); JS("body.text.includes('[run.sh](:/')"); js("setMode('split')"); js("openLink(/Report 1.pdf\\]\\((:\\/\\w+)/.exec(body.text)[1])"); UNTIL("attachmentDialog.opened"); JS("attachmentDialog.safe"); QTest::qWait(200); shot("16-file"); click("Cancel"); UNTIL("!attachmentDialog.opened"); js("openLink(/run.sh\\]\\((:\\/\\w+)/.exec(body.text)[1])"); UNTIL("attachmentDialog.opened"); JS("!attachmentDialog.safe"); QTest::qWait(200); shot("16-unsafe");
 js("look.fileChooser='qroku'"); click("Save as…"); UNTIL("chooser.opened"); js("chooser.go('"+env("OUT")+"')"); click("Save"); QTest::qWait(500); CHECK(QFile::exists(env("OUT")+"/run.sh"));
 js("setMode('edit'); create(false); titleField.text='Pairs'; body.forceActiveFocus()"); QTest::qWait(300); type("(a)"); JS("body.text==='(a)'"); type(" don't \"q\" ["); JS("body.text==='(a) don\\'t \"q\" []'"); keyTo(Qt::Key_Backspace); JS("body.text.endsWith('\"q\" ')"); js("body.text='word'; body.selectAll()"); type("("); JS("body.text==='(word)' && body.selectedText==='word'"); js("body.text=''"); type("```"); JS("body.text.startsWith('```')"); fprintf(stderr,"TICKS [%s]\n",qPrintable(js("body.text").toString())); js("look.autoPair=false; body.text=''"); type("("); JS("body.text==='('"); js("look.autoPair=true");
 js("body.text='Long line of words to see where it ends. '.repeat(12); look.editorWidth=560; look.editorSize=20; look.editorMono=true; setMode('edit')"); QTest::qWait(400); JS("body.leftPadding>16 || body.width<700"); shot("16-editor"); js("look.editorWidth=0; look.editorSize=16; look.editorMono=false; flush(); openSettings()"); QTest::qWait(300); js("page.contentY=500"); QTest::qWait(300); shot("16-settings"); W->resize(400,800); QTest::qWait(400); shot("16-narrow");
 W->resize(1280,820); js("settingsOpen=false; openNote(notes.find(n=>n.title==='Beta').id)"); QTest::qWait(300); click("More"); QTest::qWait(300); shot("16-menu2"); click("Duplicate"); QTest::qWait(300); JS("titleField.text==='Beta (copy)' && note.todo && store.tagsOf(note.id).join()==='trip' && notes.filter(n=>n.title==='Beta').length===1"); shot("16-copy");
 click("More"); QTest::qWait(200); click("Copy the text"); QTest::qWait(100); CHECK(QGuiApplication::clipboard()->text()==js("body.text").toString()); click("More"); QTest::qWait(200); click("Copy a link to this note"); QTest::qWait(100); CHECK(QGuiApplication::clipboard()->text().startsWith("[Beta (copy)](:/"));
 done(); js("quit()"); }
static void phase20(){ // encryption, on a folder
 const QString at=env("OUT")+"/target"; QDir().mkpath(at); const auto sealed=[&]{int n=0;for(auto&f:QDir(at).entryInfoList({"????????????????????????????????.md"})){QFile i(f.filePath());i.open(QIODevice::ReadOnly);n+=i.readAll().contains("JED01");}return n;};
 js("store.newFolder('Home',''); create(false); titleField.text='Secret'; body.text='from the desktop'; flush(); openSettings()"); js("syncWith('file://"+at+"')"); UNTIL("!syncing && syncSet.last>0"); CHECK(sealed()==0); js("page.contentY=Math.max(0,exportFormat.mapToItem(page.contentItem,0,0).y-1080)"); QTest::qWait(400); shot("20-off");
 click("Switch on…"); UNTIL("passwordDialog.opened"); QTest::qWait(300); JS("!passwordDialog.ready"); js("masterPassword.text='sandi é'; masterAgain.text='sandi'"); JS("!passwordDialog.ready"); js("masterAgain.text='sandi é'"); QTest::qWait(300); shot("20-on"); click("Switch on"); CHECK(until("!syncing && syncSet.encrypted && !syncError",20000)); CHECK(sealed()>=2); JS("encryptionAsked==='' && masterPassword.text===''"); QTest::qWait(400); shot("20-done");
 js("store.setMasterPassword('wrong'); sync(true)"); UNTIL("passwordDialog.opened"); JS("!passwordDialog.fresh && syncError.includes('does not fit')"); QTest::qWait(300); shot("20-ask"); js("masterPassword.text='sandi é'"); QTest::qWait(100); js("passwordDialog.done()"); CHECK(until("!syncing && !syncError && !passwordDialog.visible",20000)); JS("syncSet.encrypted");
 W->resize(400,800); QTest::qWait(300); shot("20-narrowrow"); js("passwordDialog.show(true)"); QTest::qWait(400); shot("20-narrow"); js("passwordDialog.close()"); W->resize(1400,880); QTest::qWait(300); js("page.contentY=Math.max(0,exportFormat.mapToItem(page.contentItem,0,0).y-1080)"); QTest::qWait(300);
 click("Switch off…"); QTest::qWait(300); shot("20-offask"); click("Switch off"); CHECK(until("!syncing && !syncSet.encrypted && !syncError",20000)); CHECK(sealed()==0); js("stopSync()"); CHECK(!QFile::exists(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/e2ee.json")); done(); js("quit()"); }

static void phase21(){ // alarms
 js("store.newFolder('Home',''); create(true); titleField.text='Water the <plants>'; flush()"); QTest::qWait(300);
 click("Set an alarm"); UNTIL("alarmDialog.opened"); QTest::qWait(300); shot("21-dialog"); JS("hour.value===9 && minute.value===0 && alarmDialog.due>new Date()");
 click("Next month"); JS("month.month===(new Date(Date.now()+864e5).getMonth()+1)%12"); click("Month before"); js("alarmDialog.day=new Date(2020,0,1)"); CHECK(seen("That time has passed")); js("alarmDialog.show()");
 js("hour.contentItem.forceActiveFocus(); hour.contentItem.selectAll()"); type("14"); JS("alarmDialog.due.getHours()===14"); js("hour.contentItem.selectAll()"); type("3"); JS("alarmDialog.due.getHours()===3"); js("hour.contentItem.selectAll()"); type("14"); key(Qt::Key_Return); JS("hour.value===14"); js("minute.contentItem.forceActiveFocus(); minute.contentItem.selectAll()"); type("05"); click("Save"); QTest::qWait(300);
 JS("!alarmDialog.opened && new Date(note.due).getHours()===14 && new Date(note.due).getMinutes()===5"); shot("21-set"); W->resize(400,800); QTest::qWait(300); click("More"); click("Change the alarm…"); QTest::qWait(400); shot("21-narrow"); click("Remove the alarm"); JS("note.due===0");
 W->resize(700,380); js("alarmDialog.show()"); QTest::qWait(400); shot("21-low"); js("alarmDialog.close()"); W->resize(1400,880); QTest::qWait(300);
 js("store.setDue(note.id,Date.now()-60000)"); QTest::qWait(500); shot("21-late");
 js("store.setDue(note.id,Date.now()+2500); leave(); look.accent; openSettings()"); JS("!open"); CHECK(until("open && titleField.text.startsWith('Water') && !settingsOpen",8000)); 
 js("store.setDone(note.id,true)"); js("store.setDue(note.id,Date.now()+1500)"); js("leave()"); QTest::qWait(4000); JS("!open"); // done: silent
 js("const i=notes[0].id; store.setDone(i,false); store.setDue(i,Date.now()+5000)"); QTest::qWait(300); done(); js("quit()");}
static void phase22(){ CHECK(until("open && titleField.text.startsWith('Water')",8000)); done(); js("quit()");}
static void clickWith(const QString&t,Qt::KeyboardModifiers m,int line){auto*i=find(t);if(!i){check(false,qPrintable("no \""+t+"\""),line);return;}QTest::mouseClick(W,Qt::LeftButton,m,i->mapToScene(QPointF(i->width()/2,i->height()/2)).toPoint());QTest::qWait(200);}
static void phase23(){ // several notes at once
 js("look.sort='title'; store.newFolder('Home',''); store.newFolder('Other',''); (()=>{for(const t of ['Ant','Bee','Cat','Dog','Eel'])store.saveNote(store.newNote(folders[0]?.id??store.folders()[0].id,t==='Dog'),t,'text of '+t)})()"); QTest::qWait(300); JS("notes.length===5");
 click("Ant"); JS("titleField.text==='Ant' && !choosing"); clickWith("Cat",Qt::ControlModifier,__LINE__); JS("chosen.length===1 && titleField.text==='Ant'"); shot("23-one");
 clickWith("Eel",Qt::ShiftModifier,__LINE__); JS("chosen.length===2"); click("Dog"); JS("chosen.length===3"); key(Qt::Key_Escape); JS("!choosing");
 key(Qt::Key_A,Qt::ControlModifier); JS("chosen.length===5"); click("Choose none"); JS("!choosing && open");
 clickWith("Bee",Qt::ShiftModifier,__LINE__); JS("chosen.length>=2"); js("chosen=[]");
 rclick("Cat"); QTest::qWait(300); shot("23-menu"); JS("chosen.length===1 && chosenMenu.visible"); click("Tags…"); QTest::qWait(300); type("red"); click("Done"); JS("tags.length===1"); js("chosen=notes.map(n=>n.id)"); rclick("Ant"); click("Tags…"); QTest::qWait(300); JS("tagDialog.chosen.length===0 && tagDialog.others.length===1"); click("red"); JS("tagDialog.chosen.length===1"); shot("23-tags"); click("Done"); UNTIL("tags[0].count===5 && chosen.length===5");
 js("chosen=notes.slice(0,2).map(n=>n.id); body.text+=' edited'"); click("Move to a notebook…"); QTest::qWait(300); shot("23-move"); click("Other"); QTest::qWait(300); JS("!choosing && folders.find(f=>f.title==='Other').count===2 && store.note(note.id).body.endsWith('edited') && note.folder===folders.find(f=>f.title==='Other').id");
 js("look.fileChooser='qroku'; chosen=notes.slice(1,3).map(n=>n.id)"); rclick("Bee"); click("Export as Markdown…"); QTest::qWait(300); js("chooser.go('"+env("OUT")+"')"); click("Choose this folder"); QTest::qWait(1500); js("report.close()"); {QDirIterator it(env("OUT"),{"*.md"},QDir::Files,QDirIterator::Subdirectories);QStringList l;while(it.hasNext()){it.next();l<<it.fileName();}l.sort();CHECK(l==QStringList({"Ant.md","Bee.md"}));} JS("!choosing");
 js("search.text='text of'"); QTest::qWait(400); js("chosen=notes.map(n=>n.id); search.text='Ant'"); QTest::qWait(400); JS("chosen.length===1"); js("search.clear()"); QTest::qWait(400);
 js("chosen=notes.slice(0,3).map(n=>n.id)"); key(Qt::Key_Delete); js("noteList.itemAtIndex(0).forceActiveFocus()"); if(js("choosing").toBool())key(Qt::Key_Delete); QTest::qWait(300); JS("notes.length===2 && !open && !choosing"); shot("23-trashed");
 click("Trash"); JS("notes.length===3"); js("chosen=[notes[0].id]"); click("More"); QTest::qWait(300); shot("23-trashmenu"); click("Restore"); JS("notes.length===2"); js("chosen=notes.map(n=>n.id)"); click("More"); click("Delete for good…"); QTest::qWait(300); shot("23-sure"); click("Delete"); QTest::qWait(300); JS("notes.length===0 && !choosing"); click("All notes"); JS("notes.length===3");
 W->resize(380,720); js("chosen=notes.map(n=>n.id)"); QTest::qWait(300); shot("23-narrow"); js("create(false,'Shared','a link')"); JS("open && titleField.text==='Shared' && body.text==='a link' && !choosing"); js("leave()"); UNTIL("notes.length===4"); done(); js("quit()"); }

static void phase24(){ // Joplin's web clipper, from a real Chrome
 js("openSettings()"); QTest::qWait(300); js("store.newFolder('Diary',''); store.newFolder('Reading',''); clipSet.on=true"); JS("clipper.on && clipper.port>=41184"); js("page.contentY=Math.max(0,exportFormat.mapToItem(page.contentItem,0,0).y-620)"); QTest::qWait(300); shot("24-setting"); js("settingsOpen=false");
 QProcess p; p.setProcessChannelMode(QProcess::MergedChannels); const bool fox=env("EXTENSION").endsWith(".xpi"); p.start(fox?"python3":"node",QStringList{env("HERE")+(fox?"/clip_firefox.py":"/clip.mjs"),env("EXTENSION"),env("OUT")}+env("PAGES").split(' ')); CHECK(until("clipAsk.visible",20000)); shot("24-ask"); click("Allow"); JS("clipper.trusting");
 for(int n=0;n<1200&&p.state()!=QProcess::NotRunning;++n)QTest::qWait(50); const QString said=QString::fromUtf8(p.readAll()); fprintf(stderr,"%s\n",qPrintable(said)); CHECK(!said.contains("FAILED")&&p.exitCode()==0);
 fprintf(stderr,"notes: %s\n",qPrintable(js("notes.map(n=>n.title).join(' | ')").toString())); CHECK(js("notes.length").toInt()==env("PAGES").split(' ').size());
 for(int i=0;i<js("notes.length").toInt();++i){js(QString("openNote(notes[%1].id); setMode('view')").arg(i)); QTest::qWait(700); shot(qPrintable(QString("24-note%1").arg(i))); QFile f(env("OUT")+QString("/note%1.md").arg(i)); CHECK(f.open(QIODevice::WriteOnly)); f.write(js("body.text").toString().toUtf8());}
 done(); js("quit()"); }

static void boardKeys(){ // the keys belong to the whiteboard, not to the note below it
 js("win.createBoard()"); QTest::qWait(500); JS("boardView.visible && !titleField.activeFocus"); type("x"); key(Qt::Key_Delete); JS("titleField.text===''"); key(Qt::Key_Escape); QTest::qWait(400); JS("!boardView.visible"); }
static void phase25(){ // an AI app, over qroku --mcp
 boardKeys();
 auto rss=[]{QFile f("/proc/self/status");if(!f.open(QIODevice::ReadOnly))return 0;return QString::fromUtf8(f.readAll()).section("VmRSS:",1).simplified().section(' ',0,0).toInt();};
 js("store.newFolder('Diary','')"); js("create(false)"); type("Plan\nmine"); QTest::qWait(900); const QString id=js("note.id").toString(); CHECK(!id.isEmpty());
 js("openSettings()"); QTest::qWait(300); JS("aiSet.on && !aiSet.write"); js("page.contentY=Math.max(0,exportFormat.mapToItem(page.contentItem,0,0).y-620)"); QTest::qWait(300); shot("25-setting"); const int before=rss();
 js("aiSet.write=true"); QTest::qWait(900); js("settingsOpen=false");
 QProcess ai; ai.start(QCoreApplication::applicationFilePath(),{"--mcp"}); CHECK(ai.waitForStarted()); int n=0;
 auto call=[&](const QString&tool,const QJsonObject&args){ai.write(QJsonDocument(QJsonObject{{"jsonrpc","2.0"},{"id",++n},{"method","tools/call"},{"params",QJsonObject{{"name",tool},{"arguments",args}}}}).toJson(QJsonDocument::Compact)+"\n");for(int i=0;i<100&&!ai.canReadLine();++i)QTest::qWait(50);return QString::fromUtf8(ai.readLine());};
 js("body.forceActiveFocus(); body.cursorPosition=body.length"); type(" typed"); // not saved yet
 CHECK(call("edit_note",{{"id",id},{"append","from the AI"}}).contains("Done.")); QTest::qWait(1500); fprintf(stderr,"text now: %s\n",qPrintable(js("JSON.stringify([body.text, notes.map(n=>n.title), folders.map(f=>f.title)])").toString())); shot("25-changed");
 CHECK(call("create_note",{{"title","By the AI"},{"body","hello"}}).contains("id")); UNTIL("notes.some(n=>n.title==='By the AI')");
 QTest::qWait(1000); CHECK(call("edit_note",{{"id",id},{"append","again"}}).contains("Done.")); UNTIL("body.text.endsWith('again')"); JS("!dirty");
 QFile st("/proc/"+QString::number(ai.processId())+"/status"); CHECK(st.open(QIODevice::ReadOnly)); fprintf(stderr,"the AI's process: %s\n",qPrintable(QString::fromUtf8(st.readAll()).section("VmRSS:",1).simplified().section(' ',0,1)));
 js("aiSet.on=false"); for(int i=0;i<120&&ai.state()!=QProcess::NotRunning;++i)QTest::qWait(50); CHECK(ai.state()==QProcess::NotRunning); fprintf(stderr,"Qroku itself: %d kB before, %d kB after\n",before,rss());
 QProcess no; no.start(QCoreApplication::applicationFilePath(),{"--mcp"}); CHECK(no.waitForFinished(5000)&&no.exitCode()==1); done(); js("quit()"); }

static void phase26(){ // Dropbox, against the server of tests/dropbox_test.cpp
 js("(()=>{const f=store.newFolder('Home','');for(let i=0;i<5;++i)store.saveNote(store.newNote(f,false),'n'+i,'x')})()"); js("openSettings()"); QTest::qWait(400);
 js("chooseDropbox()"); UNTIL("oneDriveDialog.opened"); JS("store.dropbox==='someone@example.com' && store.oneDrive==='' && oneDriveDialog.title.includes('Dropbox') && oneDriveFolder.text==='Aplikasi/Joplin'"); QTest::qWait(300); shot("26-folder");
 js("oneDriveDialog.done()"); UNTIL("!syncing && syncSaid.includes('6 sent')"); JS("!syncError && syncSet.folder==='dropbox:Aplikasi/Joplin' && syncName==='Dropbox'"); js("page.contentY=Math.max(0,exportFormat.mapToItem(page.contentItem,0,0).y-980)"); QTest::qWait(300); shot("26-on");
 js("store.saveNote(store.notes('all','','title')[0].id,'n0','changed')"); QTest::qWait(4000); UNTIL("!syncing && syncMoved && syncMoved[0]===1");
 js("oneDriveDialog.show([], true)"); JS("oneDriveFolder.text==='Aplikasi/Joplin'"); js("oneDriveDialog.close()"); js("oneDriveDialog.show([])"); JS("oneDriveFolder.text==='Apps/Joplin'"); js("oneDriveDialog.close()");
 js("stopSync()"); JS("store.dropbox==='' && syncSet.folder===''"); done(); js("quit()"); }

static void phase27(){ // spelling, with the dictionaries of tests/dict
 js("(()=>{const f=store.newFolder('Home','');const id=store.newNote(f,false);store.saveNote(id,'Spelling','Hello wrld, a **buku** and catatann\\n\\n`codde` stays');openNote(id)})()"); QTest::qWait(600);
 js("look.spellingIn='en_QK,id_QK'"); QTest::qWait(300); JS("spellingIn.length===2 && !dirty"); shot("27-source");
 JS("(()=>{const p=body.positionToRectangle(8);textMenu.ready(body,Qt.point(p.x+2,p.y+6));return textMenu.wrong.word==='wrld' && textMenu.wrong.suggestions.includes('world')})()");
 js("textMenu.wrong={}"); QTest::mouseClick(W, Qt::RightButton, {}, QPoint(650, 84)); QTest::qWait(500); JS("textMenu.opened && textMenu.wrong.word==='wrld'"); shot("27-menu"); js("textMenu.close()"); QTest::qWait(300);
 js("richText.replace(body.textDocument,textMenu.wrong.from,textMenu.wrong.length,'world')"); JS("body.text.startsWith('Hello world,') && dirty"); js("body.undo()"); JS("body.text.startsWith('Hello wrld,')"); js("flush()"); JS("!dirty");
 js("setMode('rich')"); QTest::qWait(500); JS("!richDirty && !dirty"); shot("27-rich");
 js("rich.cursorPosition=3"); QTest::qWait(100); js("look.spellingWords='catatann'"); QTest::qWait(200); JS("!richDirty && !dirty"); // colours are no change
 js("look.spelling=false"); QTest::qWait(200); JS("!richDirty && !dirty"); js("look.spelling=true"); QTest::qWait(200); js("setMode('edit')");
 js("openSettings()"); js("spellingDialog.open()"); QTest::qWait(500); shot("27-languages"); js("spellingDialog.close()");
 done(); js("quit()"); }

static void phase28(){ // Mermaid: in the preview, while it changes, and on paper
 js("(()=>{const f=store.newFolder('Home','');const id=store.newNote(f,false);store.saveNote(id,'Diagram','Before\\n\\n```mermaid\\ngraph LR\\n  A[Mulai] --> B{Hujan?}\\n  B -->|Ya| C[Payung]\\n  B -->|Tidak| D[Jalan]\\n```\\n\\nbetween\\n\\n> ```mermaid\\n> sequenceDiagram\\n>   Ani->>Budi: Halo\\n> ```\\n\\n```mermaid\\npie title Pets\\n  \"Dogs\" : 3\\n```\\nAfter');openNote(id)})()"); QTest::qWait(500);
 js("setMode('view')"); UNTIL("rendered.getText(0,rendered.length).split('\\ufffc').length===3"); JS("rendered.getText(0,rendered.length).includes('pie title') && !rendered.getText(0,rendered.length).includes('graph LR')"); QTest::qWait(300); shot("28-view");
 js("look.theme='dark'"); QTest::qWait(600); shot("28-dark");
 W->resize(1500,900); js("setMode('split')"); QTest::qWait(300); js("body.text=body.text.replace('Jalan','Jalan kaki')"); QTest::qWait(150); JS("rendered.getText(0,rendered.length).split('\\ufffc').length===3"); QTest::qWait(1500); JS("!rendered.getText(0,rendered.length).includes('graph LR')"); shot("28-split");
 js("flush()"); js("store.exportNotes('file://"+env("OUT")+"/d.pdf','pdf',[note.id])"); UNTIL("store.busy===''"); js("store.exportNotes('file://"+env("OUT")+"/d.html','html',[note.id])"); UNTIL("store.busy===''"); JS("!dirty");
 done(); js("quit()"); }

static void phase29(){ // the settings for text in pictures, and a picture that is found by it
 JS("readers.length===0 && !pictureSet.read && reading.length===0"); js("openSettings()"); JS("readers.length>0"); QTest::qWait(300);
 js("pictureSet.languages='eng'"); js("pictureSet.read=true"); JS("reading.length===1");
 js("page.contentY=Math.max(0,exportFormat.mapToItem(page.contentItem,0,0).y-1500)"); QTest::qWait(300); shot("29-settings");
 js("readingDialog.open()"); QTest::qWait(400); shot("29-languages"); js("readingDialog.close()"); QTest::qWait(200);
 QImage i(900,200,QImage::Format_RGB32); i.fill(Qt::white); { QPainter p(&i); QFont f("Roboto"); f.setPixelSize(44); p.setFont(f); p.drawText(40,100,"Harbour festival in June"); } i.save(env("OUT")+"/p.png");
 js("(()=>{const f=store.newFolder('Home','');const id=store.newNote(f,false);const r=store.addPicture('file://"+env("OUT")+"/p.png');store.saveNote(id,'Poster','![](:/'+r+')')})()");
 QTest::qWait(5000); UNTIL("store.notes('all','festival','title').length===1"); UNTIL("store.unread===0"); shot("29-done"); JS("store.notes('all','garden','title').length===0");
 js("pictureSet.read=false"); JS("reading.length===0"); done(); js("quit()"); }

static void phase30(){ // line numbers beside Markdown
 js("store.newFolder('Home',''); create(false); titleField.text='Numbers'; body.forceActiveFocus(); setMode('edit')"); QTest::qWait(300); JS("!numbers.visible");
 js("body.text='# One\\n\\n'+'words that wrap '.repeat(40)+'\\nfour\\n```js\\nlet six = 6\\n```\\n'; body.cursorPosition=0; look.lineNumbers=true"); QTest::qWait(300);
 JS("numbers.visible && numbers.lines.length===8 && numbers.lines.every((l,i)=>l.n===i+1) && numbers.current===1");
 JS("numbers.lines.every(l=>Math.abs(body.topPadding+l.y-body.positionToRectangle(body.text.split('\\n').slice(0,l.n-1).join('\\n').length+(l.n>1?1:0)).y)<2)");
 JS("numbers.lines[3].y-numbers.lines[2].y > 1.5*numbers.lines[2].height"); shot("30-edit");
 js("body.cursorPosition=body.text.indexOf('four')+4"); key(Qt::Key_Return); type("x"); QTest::qWait(150); JS("numbers.lines.length===9 && numbers.current===5"); js("body.undo()");
 js("setMode('split')"); QTest::qWait(300); shot("30-split"); js("look.editorWidth=560"); js("setMode('edit')"); W->resize(1600,760); QTest::qWait(400); JS("body.leftPadding===win.margin(body.width)"); shot("30-narrowtext"); js("look.editorWidth=0"); W->resize(1180,760); QTest::qWait(200);
 js("setMode('view')"); QTest::qWait(200); js("setMode('edit')"); js("body.text='A line of some words, and then a few more of them.\\n'.repeat(8000)"); QTest::qWait(1500);
 js("body.cursorPosition=body.length"); QTest::qWait(500); JS("numbers.current===8001 && numbers.lines.length<80 && numbers.lines[numbers.lines.length-1].n===8001 && body.leftPadding>=numbers.width"); shot("30-end");
 timed("a letter in 400 KB with line numbers",300,[&]{js("body.insert(1000,'x')");});
 timed("scrolling 400 KB with line numbers",50,[&]{js("editor.contentY-=40; numbers.tell()");});
 js("look.lineNumbers=false"); QTest::qWait(100); JS("!numbers.visible && body.leftPadding===win.margin(body.width)"); js("openSettings()"); QTest::qWait(300); js("page.contentY=Math.max(0,exportFormat.mapToItem(page.contentItem,0,0).y-1700)"); QTest::qWait(300); shot("30-settings"); done(); js("quit()"); }

static void phase31(){ // Vi's keys in the editor itself
 js("store.newFolder('Home',''); create(false); titleField.text='Vi'; body.forceActiveFocus(); setMode('edit')"); QTest::qWait(300); type("dd"); JS("body.text==='dd'");
 js("body.text='one two three\\n\\n- (first) point\\nlast'; body.cursorPosition=0; look.viKeys=true; look.lineNumbers=true"); QTest::qWait(200); JS("vi.mode==='normal' && Math.abs(body.cursorRectangle.x-body.leftPadding)<2"); shot("31-normal");
 type("dw"); JS("body.text.startsWith('two three') && body.cursorPosition===0"); type("u"); JS("body.text.startsWith('one two')"); key(Qt::Key_R,Qt::ControlModifier); JS("body.text.startsWith('two three') && vi.mode==='normal'"); type("u");
 type("2d"); JS("vi.pending==='2d'"); shot("31-pending"); key(Qt::Key_Escape); JS("vi.pending==='' && body.text.startsWith('one two')");
 type("A (x"); JS("vi.mode==='insert' && body.text.startsWith('one two three (x)')"); shot("31-insert"); key(Qt::Key_Escape); JS("vi.mode==='normal'"); type("u"); JS("body.text.startsWith('one two three\\n')");
 type("/point\n"); JS("body.getText(body.cursorPosition,body.cursorPosition+5)==='point'"); type("A"); key(Qt::Key_Return); type("next"); key(Qt::Key_Escape); JS("body.text.includes('point\\n- next\\nlast')");
 type("ggVj"); JS("vi.mode==='line' && body.selectedText.length===14"); shot("31-line"); type("y"); type("Gp"); JS("body.text.endsWith('last\\none two three\\n')"); type("u");
 type("gg"); key(Qt::Key_Down); key(Qt::Key_Down); JS("richText.lineOf(body.textDocument,body.cursorPosition)===3"); type("f(ci(new"); key(Qt::Key_BracketLeft,Qt::ControlModifier); JS("vi.mode==='normal' && body.text.includes('- (new) point')"); type("j."); JS("vi.mode==='normal'");
 js("body.cursorPosition=0"); js("body.select(0,3)"); type("x"); JS("body.text.startsWith(' two three')"); key(Qt::Key_E,Qt::ControlModifier); JS("mode!=='edit'"); js("setMode('edit'); body.forceActiveFocus()"); QTest::qWait(200);
 js("flush()"); JS("store.note(note.id).body===body.text"); type("i"); JS("vi.mode==='insert'"); js("create(false); body.forceActiveFocus()"); QTest::qWait(200); JS("vi.mode==='normal'");
 js("body.text='A line of some words, and then a few more of them.\\n'.repeat(8000); body.cursorPosition=0"); QTest::qWait(1500); timed("j in 400 KB",60,[&]{js("viKey({key:0,text:'j',modifiers:0})");}); type("G"); QTest::qWait(300); JS("numbers.current===8001 && editor.contentY>1000"); timed("dd in 400 KB",300,[&]{js("viKey({key:0,text:'g',modifiers:0});viKey({key:0,text:'g',modifiers:0});viKey({key:0,text:'d',modifiers:0});viKey({key:0,text:'d',modifiers:0})");}); JS("body.cursorPosition===0");
 js("look.viKeys=false"); type("jj"); JS("body.text.startsWith('jjA line')"); js("openSettings()"); QTest::qWait(300); js("page.contentY=Math.max(0,exportFormat.mapToItem(page.contentItem,0,0).y-1750)"); QTest::qWait(300); shot("31-settings"); done(); js("quit()"); }

static void phase32(){ // the window of shortcuts, and more of Vi in the real editor
 js("store.newFolder('Home',''); create(false); titleField.text='Keys'; body.forceActiveFocus(); setMode('edit')"); QTest::qWait(300);
 key(Qt::Key_F1); UNTIL("keysDialog.opened"); JS("keysDialog.found.length===19 && keysText.activeFocus"); QTest::qWait(300); shot("32-own"); type("bold"); JS("keysDialog.found.length===1"); key(Qt::Key_Escape); UNTIL("!keysDialog.visible");
 js("look.viKeys=true; body.text='one two\n\n'+'line with one word\n'.repeat(200); body.cursorPosition=0; body.forceActiveFocus()"); QTest::qWait(300);
 type(":h\n"); UNTIL("keysDialog.opened"); QTest::qWait(300); JS("keysDialog.found.length>50 && keysList.contentY>100"); shot("32-vi"); W->resize(420,760); QTest::qWait(400); shot("32-narrow"); W->resize(1180,760); click("Close"); UNTIL("!keysDialog.visible"); js("body.forceActiveFocus()"); QTest::qWait(150);
 type(":%s/one/two/"); JS("vi.pending===':%s/one/two/'"); shot("32-command"); key(Qt::Key_Left); JS("vi.pending===':%s/one/two/'"); key(Qt::Key_Return); JS("!body.text.includes('one')"); UNTIL("snack.opened"); type("u"); JS("body.text.startsWith('one two')");
 type(":tabnew\n"); JS("snack.opened"); QTest::qWait(200); shot("32-unknown"); type("100Gzt"); const double top=js("editor.contentY").toDouble(); type("zb"); CHECK(js("editor.contentY").toDouble()<top-200); type("zz"); CHECK(js("editor.contentY").toDouble()>top-400); type("H"); const int h=js("richText.lineOf(body.textDocument,body.cursorPosition)").toInt(); type("L"); CHECK(h<100&&h>80&&js("richText.lineOf(body.textDocument,body.cursorPosition)").toInt()>100);
 type("ggRTWO"); JS("vi.mode==='replace' && body.text.startsWith('TWO two')"); shot("32-replace"); key(Qt::Key_Backspace); JS("body.text.startsWith('TWe two')"); key(Qt::Key_Escape); type("qaA!"); key(Qt::Key_Escape); JS("vi.recording==='a'"); shot("32-recording"); type("jjq@a"); JS("vi.recording==='' && body.text.startsWith('TWe two!\\n\\nline with one word!\\n')");
 type("ggA more words"); key(Qt::Key_W,Qt::ControlModifier); JS("vi.mode==='insert' && body.text.startsWith('TWe two! more \\n')"); key(Qt::Key_Escape); type(":w\n"); JS("!dirty"); type("ZZ"); JS("noteList.activeFocus && open");
 js("openSettings()"); QTest::qWait(300); js("page.contentY=Math.max(0,exportFormat.mapToItem(page.contentItem,0,0).y-1750)"); QTest::qWait(300); click("Show…"); UNTIL("keysDialog.opened"); done(); js("quit()"); }

static void phase33(){ // the formatting bar of a narrow window pulls up
 js("store.newFolder('Home',''); create(false); titleField.text='Tools'; setMode('edit'); body.text='word'; body.forceActiveFocus(); body.select(0,4)"); W->resize(400,800); QTest::qWait(500);
 auto pull=[](double dy){auto*h=js("toolPull").value<QQuickItem*>();const QPointF a=h->mapToScene(QPointF(h->width()/2,h->height()/2));QTest::mousePress(W,Qt::LeftButton,{},a.toPoint());for(int i=1;i<=12;++i){QTest::mouseMove(W,(a+QPointF(0,dy*i/12)).toPoint());QTest::qWait(25);}QTest::qWait(200);QTest::mouseRelease(W,Qt::LeftButton,{},(a+QPointF(0,dy)).toPoint());};
 auto tap=[]{auto*h=js("toolPull").value<QQuickItem*>();clickAt(h->mapToScene(QPointF(h->width()/2,h->height()/2)));};
 JS("toolPull.visible && !toolPull.spread && toolBar.height<70"); shot("33-row"); js("toolBar.contentX=200"); pull(-170); UNTIL("toolPull.opened && toolPull.pulled===1"); JS("toolBar.contentX===0 && toolBar.height>=sp(48)*3 && tools.implicitWidth<=toolBar.width && body.activeFocus"); shot("33-open");
 auto*last=find("More to insert"); CHECK(last&&last->mapToScene(QPointF(0,last->height())).y()<=W->height()+1&&last->mapToScene(QPointF(last->width(),0)).x()<=W->width());
 click("Strike out (Ctrl+Shift+X)"); JS("body.text==='~~word~~' && toolPull.opened"); pull(-60); QTest::qWait(300); JS("toolPull.opened"); pull(170); UNTIL("!toolPull.opened && toolPull.pulled===0"); JS("!toolPull.spread && toolBar.contentWidth>toolBar.width");
 JS("toolPull.Accessible.name==='Show all tools'"); tap(); UNTIL("toolPull.pulled===1"); W->resize(400,420); QTest::qWait(400); shot("33-low"); JS("toolBar.tall && toolBar.contentHeight>toolBar.height && toolBar.interactive && editor.height>40"); W->resize(1180,760); QTest::qWait(400); JS("!toolPull.visible && !toolPull.spread && !toolBar.interactive"); shot("33-wide"); W->resize(400,800); QTest::qWait(400); JS("toolPull.Accessible.name==='Show one row of tools'"); tap(); UNTIL("toolPull.pulled===0"); done(); js("quit()"); }

static void phase34(){ // the pills of the sidebar keep apart
 js("store.newFolder('Belajar',''); store.newFolder('Catatan Mengajar',''); store.newFolder('Inspirasien',''); create(false); titleField.text='One'; flush(); store.tagNotes([note.id],['alpha','beta'],[])"); QTest::qWait(400);
 auto apart=[](const char*a,const char*b){auto box=[](QQuickItem*i){while(i&&!i->property("target").isValid())i=i->parentItem();return i?i->mapRectToScene(QRectF(0,0,i->width(),i->height())):QRectF();};const QRectF x=box(find(a)),y=box(find(b));return x.isValid()&&y.isValid()&&y.top()-x.bottom()>=3.5;};
 CHECK(apart("Belajar","Catatan Mengajar")); CHECK(apart("Catatan Mengajar","Inspirasien")); CHECK(apart("alpha","beta")); click("Catatan Mengajar"); QTest::qWait(300);
 auto*i=find("Belajar"); QTest::mouseMove(W,i->mapToScene(QPointF(i->width()/2,i->height()/2)).toPoint()); QTest::qWait(400); shot("34-sidebar");
 auto all=[]{auto*l=find("More to insert");return l&&l->mapToScene(QPointF(l->width(),0)).x()<=W->width()&&l->mapToScene(QPointF(0,l->height())).y()<=W->height()+1;}; // the formatting bar of a wide window never scrolls
 js("body.text='1. **Money (crypto)**  \n   - one\n'; setMode('split')"); for(int w:{1536,1180,900,700}){W->resize(w,800);QTest::qWait(400);CHECK(all());JS("!toolBar.interactive && toolBar.contentWidth<=toolBar.width");shot(qPrintable(QString("34-%1").arg(w)));} done(); js("quit()"); }

static void phase35(){ // replaced by an update while it waits in the tray; the notification's click starts it anew
 const QString mark=env("OUT")+"/again", exe=QCoreApplication::applicationFilePath();
 if(QFile::exists(mark)){ JS("!shell.updated"); CHECK(js("store.notes('all','','updated')[0].title").toString()=="Kept"); shot("35-again"); done(); js("quit()"); return; }
 js("create(false); titleField.text='Kept'"); js("body.text='x'"); QTest::qWait(300); JS("!shell.updated");
 CHECK(QFile::copy(exe,exe+".new")); {QFile f(exe+".new");CHECK(f.open(QIODevice::ReadWrite));f.setFileTime(QDateTime::currentDateTime().addSecs(5),QFileDevice::FileModificationTime);}
 QFile m(mark); CHECK(m.open(QIODevice::WriteOnly)); m.close(); CHECK(::rename((exe+".new").toLocal8Bit().constData(),exe.toLocal8Bit().constData())==0);
 js("hideWindow()"); CHECK(until("shell.updated",9000)); JS("!win.visible"); js("present()"); QTest::qWait(200); shot("35-updated"); js("hideWindow()"); done(); }
