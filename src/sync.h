// Synchronisation with a target that the real Joplin can use at the same time.
#pragma once
#include "connection.h"
#include "joplin.h"
#include <functional>
#include <memory>

namespace Joplin {
struct Refused : Failure {}; // the target will not have this one file; the others may go on

// Where the files are. Names are Joplin's: "<id>.md", ".resource/<id>", "info.json".
// Every call throws Failure when the target cannot be reached.
class Target {
public:
    virtual ~Target() = default;
    // The files in the root with their versions: any text that changes whenever the file does.
    virtual QHash<QString, QString> list() = 0;
    virtual bool read(const QString &name, QIODevice &out) = 0; // false if there is no such file
    // Returns the new version. expected: the version it replaces, "" for a new file; if the file is
    // no longer at that one, nothing is written and the result is null. A null expected skips the check.
    virtual QString write(const QString &name, QIODevice &in, const QString &expected) = 0;
    virtual void remove(const QString &name) = 0; // no error if it is gone already
};
std::unique_ptr<Target> folderTarget(const QString &path);

struct SyncResult {
    QString error;  // what was done until then stays done; the next run goes on from there
    int uploaded = 0, downloaded = 0, removedThere = 0, removedHere = 0;
    int conflicts = 0; // notes changed on both sides: the target's is in place, the one from here in conflictFolder
    int skipped = 0;   // locked or unknown: left alone on the target
    int missing = 0;   // attachments whose file is gone
    int unreadable = 0; // encrypted, with a key that is not here or in too old a way: likewise
    int encrypted = -1; // whether the target is, for this device: 1, 0, or -1 if the run did not get to know
    bool locked = false; // the master password is missing, or does not fit
};
// End-to-end encryption, as Joplin's. Whether it is on is the target's own state, for all devices; change alters it.
struct Encryption {
    QString password;
    enum { Keep, On, Off } change = Keep;
};
// Told now and then: item number done of total. The total may still grow a little.
using SyncProgress = std::function<void(int done, int total)>;
// key names the target: what is known about one says nothing about another.
SyncResult sync(Target &target, const QString &key, const QString &database, const QString &resourceDir, const QString &conflictFolder, const SyncProgress &progress = {}, const Encryption &encryption = {});
}
