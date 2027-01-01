#include <QApplication>
#include <QDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QDir>
#include <QtTest/QTest>
#include <QQuickItem>
#include <QQuickWindow>
#include <QQmlExpression>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QTextDocument>
#include <csignal>
#include <QElapsedTimer>
static QQuickWindow *W; static QQmlApplicationEngine *G; static int fails, passes;
static QString env(const char *n){return qEnvironmentVariable(n);}
static QVariant js(const QString &c){QQmlExpression e(G->contextForObject(W),W,c);QVariant v=e.evaluate();if(e.hasError()){++fails;fprintf(stderr,"FAIL js %s: %s\n",qPrintable(c),qPrintable(e.error().toString()));}return v;}
static void shot(const char *n){int k=0;for(auto*x:QGuiApplication::allWindows())if(auto*q=qobject_cast<QQuickWindow*>(x);q&&q!=W&&q->isVisible())q->grabWindow().save(env("OUT")+"/"+n+"-w"+QString::number(k++)+".png");else if(!q&&x->isVisible())fprintf(stderr,"other window: %s %s\n",x->metaObject()->className(),qPrintable(x->title()));W->grabWindow().save(env("OUT")+"/"+n+".png");}
static void check(bool ok,const char *what,int line){if(ok){++passes;return;}++fails;fprintf(stderr,"FAIL %d: %s\n",line,what);shot(qPrintable(QString("fail%1").arg(line)));}
#define CHECK(x) check(x,#x,__LINE__)
#define JS(x) check(js(x).toBool(),x,__LINE__)
static void walk(QQuickItem *i,const QString &t,QList<QQuickItem*> &out){
 if(!i->isVisible()||i->opacity()==0)return;
 for(const char *p:{"text","tip"})if(i->property(p).toString()==t&&i->width()>0){out<<i;break;}
 auto k=i->childItems();std::stable_sort(k.begin(),k.end(),[](auto a,auto b){return a->z()<b->z();});
 for(auto c:k)walk(c,t,out);}
static bool first=false;
static QQuickItem *find(const QString &t){
 for(QWindow *any:QGuiApplication::allWindows()){auto*w=qobject_cast<QQuickWindow*>(any);if(!w||!w->isVisible()||(w!=W&&!w->contentItem()))continue; bool other=false; for(auto*x:QGuiApplication::allWindows())if(x!=W&&x->isVisible()&&qobject_cast<QQuickWindow*>(x)&&x->width()>200)other=true; if(w==W&&other)continue;
 QList<QQuickItem*> o;walk(w->contentItem(),t,o);if(first)std::reverse(o.begin(),o.end());
 for(int i=o.size()-1;i>=0;--i){QPointF p=o[i]->mapToScene(QPointF(o[i]->width()/2,o[i]->height()/2));if(p.x()>0&&p.y()>0&&p.x()<w->width()&&p.y()<w->height()&&o[i]->isEnabled())return o[i];}}return nullptr;}
static void clickAt(QPointF p,Qt::MouseButton b=Qt::LeftButton,QQuickWindow*w=nullptr){if(!w)w=W;QTest::mouseMove(w,p.toPoint());QTest::mouseClick(w,b,{},p.toPoint());QTest::qWait(qEnvironmentVariableIntValue("SLOW")?700:260);}
static bool click_(const QString &t,int line,Qt::MouseButton b=Qt::LeftButton){QQuickItem *i=nullptr;for(int n=0;n<20&&!(i=find(t));++n)QTest::qWait(50);
 if(!i){check(false,qPrintable("no \""+t+"\" to click"),line);return false;}clickAt(i->mapToScene(QPointF(i->width()/2,i->height()/2)),b,i->window());return true;}
#define click(...) click_(__VA_ARGS__ ,__LINE__)
#define rclick(t) (first=true,click_(t,__LINE__,Qt::RightButton),first=false)
static bool seen(const QString &t){for(int n=0;n<20;++n){if(find(t))return true;QTest::qWait(50);}return false;}
static void type(const QString &t){for(QChar c:t){if(c=='\n')QTest::keyClick(W,Qt::Key_Return);else QTest::sendKeyEvent(QTest::Click,W,Qt::Key_unknown,QString(c),Qt::NoModifier);}QTest::qWait(60);}
static void key(int k,Qt::KeyboardModifiers m={}){QTest::keyClick(W,Qt::Key(k),m);QTest::qWait(150);}
static bool until(const QString &c,int ms=5000){for(int n=0;n<ms/50;++n){if(js(c).toBool())return true;QTest::qWait(50);}return false;}
#define UNTIL(x) check(until(x),x,__LINE__)
static void done(){fprintf(stderr,"%s: %d passed, %d failed\n",qPrintable(env("PHASE")),passes,fails);fflush(stderr);}
