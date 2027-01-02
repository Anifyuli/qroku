// Another device: a store of its own that synchronises with a folder.
//   device <data dir> new|clip|save|sync <folder> [password [on|off]]|list …
#include "connection.h"
#include "store.h"
#include "sync.h"
#include <QGuiApplication>
int main(int c,char**v){QGuiApplication a(c,v);QStringList A=a.arguments();QString d=A[1],db=d+"/t.sqlite";Store s(db);auto id=[&](QString t){return s.notes("all",'"'+t+'"',"title").value(0).toMap()["id"].toString();};QString op=A[2];
 if(op=="sync"){auto r=Joplin::sync(*Joplin::folderTarget(A[3]),"x",db,d+"/resources","Conflicts",{},{A.value(4),A.value(5)=="on"?Joplin::Encryption::On:A.value(5)=="off"?Joplin::Encryption::Off:Joplin::Encryption::Keep});printf("qroku: %s up %d down %d there %d here %d conflicts %d skipped %d missing %d\n",qPrintable(r.error),r.uploaded,r.downloaded,r.removedThere,r.removedHere,r.conflicts,r.skipped,r.missing);}
 if(op=="save")printf("save %d\n",s.saveNote(id(A[3]),A[3],A[4]));
 if(op=="new"){auto f=s.newFolder(A[3]);auto n=s.newNote(f,true);printf("new %d\n",s.saveNote(n,A[4],A[5]));}
 if(op=="clip")printf("clip %d\n",!s.addClip("",A[3],A[4],{"web"},A[5]).isEmpty());
 if(op=="list")for(auto&n:s.notes("all","","title")){auto m=s.note(n.toMap()["id"].toString());printf("  %s | %s | done %d | %s\n",qPrintable(m["title"].toString()),qPrintable(m["body"].toString().left(30).simplified()),m["done"].toBool(),qPrintable(n.toMap()["folder"].toString()));}}
