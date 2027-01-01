import dbus, dbus.service, sys
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib
DBusGMainLoop(set_as_default=True); I='org.freedesktop.Notifications'
class N(dbus.service.Object):
    @dbus.service.method(I,in_signature='susssasa{sv}i',out_signature='u')
    def Notify(self,app,rep,icon,summary,body,actions,hints,timeout):
        print('NOTIFY',summary,'|',body,'|',list(map(str,actions)),int(timeout),flush=True)
        GLib.timeout_add(1500,self.hit); return 7
    def hit(self): self.ActivationToken(7,'tok'); self.ActionInvoked(7,'default'); return False
    @dbus.service.signal(I,signature='us')
    def ActionInvoked(self,i,k): pass
    @dbus.service.signal(I,signature='us')
    def ActivationToken(self,i,k): pass
b=dbus.SessionBus(); n=dbus.service.BusName(I,b); N(b,'/org/freedesktop/Notifications'); GLib.MainLoop().run()
