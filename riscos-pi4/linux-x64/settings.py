#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Optional GTK 3 settings editor for one Pi4Emu Linux instance."""
import sys
import os
from pathlib import Path
from argparse import ArgumentParser
import pi4
import sd_backup
import pi4_rom
from threading import Thread

try:
    import gi
    gi.require_version('Gtk','3.0')
    from gi.repository import Gtk, GLib
except (ImportError, ValueError):
    raise SystemExit('The settings window needs python3-gi and gir1.2-gtk-3.0. '
                     'The pi4.py command line works without GTK.')


class Settings(Gtk.Window):
    def __init__(self, root):
        super().__init__(title='Pi4Emu  ·  Linux settings')
        self.root = root.resolve(strict=True)
        self.path = self.root/'pi4.json'
        self.cfg = pi4.load(self.path)
        self.inputs = {}
        self.start_requested = False
        self.set_default_size(550, 680)
        self.set_border_width(18)
        self.set_resizable(True)
        body = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=12)
        self.add(body)

        def label(text, wrap=False):
            widget = Gtk.Label(label=text, xalign=0)
            widget.set_line_wrap(wrap)
            widget.set_max_width_chars(54)
            return widget

        heading = label('')
        heading.set_markup('<span size="x-large" weight="bold">RISC OS Pi 4</span>')
        body.pack_start(heading,False,False,0)
        self.state = label('',True)
        body.pack_start(self.state,False,False,0)
        grid = Gtk.Grid(column_spacing=24,row_spacing=7)
        scroll = Gtk.ScrolledWindow()
        scroll.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        scroll.add(grid)
        body.pack_start(scroll,True,True,0)
        def option(name, title, titles, description):
            control = Gtk.ComboBoxText()
            row = len(self.inputs)
            self.inputs[name] = control
            for value, caption in zip(pi4.CHOICES[name],titles,strict=True):
                control.append(value, caption)
            control.set_active_id(self.cfg[name])
            control.set_hexpand(True)
            control.set_tooltip_text(description)
            text=label(title)
            text.set_mnemonic_widget(control)
            grid.attach(text,0,row,1,1)
            grid.attach(control,1,row,1,1)

        option('boot','Boot from',['SDFS','HostFS'],
               'Choose SDFS for the first boot. Run SetupHost once before selecting HostFS.')
        option('mode','Startup resolution',['Automatic (RISC OS)']+
               [s.replace('x',' × ') for s in pi4.MODES[1:]],
               'Select a preferred display timing. Resizing the window keeps square pixels.')
        option('ram','Memory',['2 GB','4 GB'],'4 GB requires additional host memory.')
        option('backing','RAM storage',['Automatic','System memory','Temporary file'],
               'Automatic uses a temporary file for 4 GB in WSL. Files use local disk space until the emulator exits.')
        option('renderer','Display',['Direct updates · fit','SDL compatibility','Direct updates · centre at 1:1'],
               'Centre at 1:1 keeps native pixels in larger windows. Smaller windows always fit the desktop.')
        option('refresh','Guest refresh rate',['60 Hz','30 Hz'],'Select the guest vertical sync rate.')
        option('colours','Colour order',['Automatic (ROM)','RISC OS 5.31','ROM default'],
               'Automatic uses native colours for the stock 5.30 ROM and the correction for 5.31.')
        option('sound','Sound',['Automatic','Off','SDL audio'],
               'Automatic uses SDL audio on native Linux and starts silently in WSL.')
        option('network','HostNet',['Off','Use host sockets'],
               'Allows guest applications to use network sockets with your Linux account.')
        option('dns','DNS server',['Automatic (Linux)','Use SD card','Manual IPv4'],
               'Redirect the factory DNS server only. Custom RISC OS resolvers are left alone.')
        option('bridge','Control Bridge',['Enabled, private','Off'],
               'Allow local control, screenshots and PiControl guest commands through a private socket.')

        self.no_usb = Gtk.CheckButton(label='Do not autoconnect USB drives')
        self.no_usb.set_active(self.cfg['usb'] == 'off')
        self.no_usb.set_tooltip_text('Removable FAT32 sticks open read/write. Dismount requests safe removal in Linux.')
        row = len(self.inputs)
        self.address = Gtk.Entry()
        self.address.set_max_length(15)
        self.address.set_text(self.cfg['dns_address'])
        grid.attach(label('DNS IPv4 address'),0,row,1,1)
        grid.attach(self.address,1,row,1,1)
        def dns_controls(*_):
            enabled = self.inputs['network'].get_active_id() == 'on'
            self.inputs['dns'].set_sensitive(enabled)
            self.address.set_sensitive(enabled and self.inputs['dns'].get_active_id() == 'manual')
        for key in ('network','dns'):
            self.inputs[key].connect('changed',dns_controls)
        dns_controls()
        grid.attach(self.no_usb, 0, row+1, 2, 1)
        row += 2
        romline = Gtk.Box(spacing=5)
        self.rom = Gtk.FileChooserButton.new('Select a Pi RISCOS.IMG or ROM ZIP', Gtk.FileChooserAction.OPEN)
        self.rom.set_width_chars(17)
        self.rom.set_tooltip_text('Choose a trusted Pi RISCOS.IMG or ROM ZIP. The SD and HostFS stay shared. Back up first.')
        self.rom.set_filename(str(self.root/self.cfg['rom']))
        romline.pack_start(self.rom,True,True,0)
        reset = Gtk.Button(label='Bundled ROM')
        reset.connect('clicked',lambda _:self.rom.set_filename(str(self.root/'RISCOS.IMG')))
        romline.pack_start(reset,False,False,0)
        image_label = label('ROM image')

        def image_title(chooser):
            selected = chooser.get_filename()
            if selected:
                item = Path(selected)
                if item == self.root/'RISCOS.IMG':
                    image_label.set_text('ROM · 5.31')
                elif item == self.root/'ROMs'/pi4_rom.ROM530/'RISCOS.IMG':
                    image_label.set_text('ROM · 5.30')
                else:
                    image_label.set_text('ROM image')
                chooser.set_tooltip_text(f'{item}\nSelect a trusted Pi image or ZIP. Back up the shared SD first.')

        self.rom.connect('selection-changed',image_title)
        image_title(self.rom)
        grid.attach(image_label,0,row,1,1)
        grid.attach(romline,1,row,1,1)

        self.working = False
        sd = Gtk.Box(spacing=6)
        self.backup = Gtk.Button(label='Back up SD')
        self.backup.set_tooltip_text('Save a verified copy of the stopped SD layer in Backups.')
        self.backup.connect('clicked', self.sd_action, False)
        sd.pack_start(self.backup, True, True, 0)
        self.restore = Gtk.Button(label='Restore SD…')
        self.restore.connect('clicked', self.sd_action, True)
        self.restore.set_tooltip_text('Choose a backup. Restoring also saves the current layer.')
        sd.pack_start(self.restore, True, True, 0)
        grid.attach(label('SD card'), 0, row+1, 1, 1)
        grid.attach(sd, 1, row+1, 1, 1)

        body.pack_start(Gtk.Separator(),False,False,0)
        storage = label('HostFS    '+str(self.root/'HostFS'), True)
        storage.set_selectable(True)
        storage.set_tooltip_text('This is the Linux folder shared with the emulated desktop.')
        body.pack_start(storage,False,False,0)
        controls = Gtk.Box(spacing=8)
        close = Gtk.Button(label='Cancel')
        close.connect('clicked',lambda _:self.destroy())
        controls.pack_start(close,False,False,0)
        self.start = Gtk.Button(label='Save and start')
        self.start.get_style_context().add_class('suggested-action')
        self.start.connect('clicked',self.commit,True)
        controls.pack_end(self.start,False,False,0)
        store = Gtk.Button(label='Save')
        store.connect('clicked', self.commit,False)
        controls.pack_end(store,False,False,0)
        body.pack_start(controls,False,False,0)
        self.check_busy()

    def check_busy(self):
        if self.working:
            return True
        try:
            with pi4.acquire(self.root):
                pass
            self.state.set_text('Settings apply the next time this desktop starts.')
            ready = True
        except (OSError,ValueError):
            self.state.set_text('This desktop is in use. Saved settings apply after shutdown.')
            ready = False
        self.start.set_sensitive(ready)
        self.backup.set_sensitive(ready)
        self.restore.set_sensitive(ready)
        return True

    def alert(self, title, message, error=False):
        dialog = Gtk.MessageDialog(transient_for=self, modal=True,
                   message_type=Gtk.MessageType.ERROR if error else Gtk.MessageType.INFO,
                   buttons=Gtk.ButtonsType.CLOSE, text=title)
        dialog.format_secondary_text(message)
        dialog.run()
        dialog.destroy()

    def choose_backup(self, boot):
        names = sd_backup.snapshots(self.root, boot)
        if not names:
            self.alert('No SD backups yet', 'Use Back up SD to create the first copy.')
            return None
        dialog = Gtk.MessageDialog(transient_for=self, modal=True,
                   message_type=Gtk.MessageType.WARNING, text='Restore this SD backup?')
        dialog.format_secondary_text(
            'The selected copy will replace the writable SD layer. '
            'A safety copy of the current layer will be saved first. '
            'HostFS files, ROM and settings will stay as they are.')
        choices = Gtk.ComboBoxText()
        for name in names:
            stamp, clock, reason, ident = name.split('_')
            kind = 'Safety copy' if reason == 'before-restore' else 'Manual'
            choices.append(name, f"{stamp}   {clock.replace('-', ':')}   ·   {kind}   {ident}")
        choices.set_active(0)
        dialog.get_message_area().pack_start(choices, False, False, 8)
        dialog.add_button('Cancel', Gtk.ResponseType.CANCEL)
        replace = dialog.add_button('Restore SD', Gtk.ResponseType.OK)
        replace.get_style_context().add_class('destructive-action')
        dialog.set_default_response(Gtk.ResponseType.CANCEL)
        dialog.show_all()
        answer = dialog.run()
        selected = choices.get_active_id()
        dialog.destroy()
        return selected if answer == Gtk.ResponseType.OK else None

    def sd_action(self, widget, restore):
        if self.working:
            return
        try:
            boot = self.inputs['boot'].get_active_id()
            name = self.choose_backup(boot) if restore else None
        except (OSError, ValueError) as exc:
            self.alert('Cannot read SD backups', str(exc), True)
            return
        if restore and not name:
            return

        self.working = True
        self.set_deletable(False)
        self.get_child().set_sensitive(False)
        self.state.set_text('Checking the base image and copying the SD layer…')

        def finished(title, message, error):
            self.working = False
            self.set_deletable(True)
            self.get_child().set_sensitive(True)
            self.check_busy()
            self.alert(title, message, error)
            return False

        def run():
            try:
                if restore:
                    safety = sd_backup.restore(self.root, name, boot)
                    GLib.idle_add(finished, 'SD restored',
                                  f'The previous SD layer is saved in {safety}', False)
                else:
                    dest = sd_backup.backup(self.root, boot)
                    GLib.idle_add(finished, 'SD backup verified',
                                  f'Saved in {dest}. Keep the original card.img and back up HostFS separately.', False)
            except Exception as exc:
                GLib.idle_add(finished, 'SD operation failed', str(exc), True)

        Thread(target=run, name='pi4-sd').start()

    def values(self):
        cfg = {name:widget.get_active_id() for name,widget in self.inputs.items()}
        cfg['usb'] = 'off' if self.no_usb.get_active() else 'on'
        cfg['dns_address'] = self.address.get_text().strip()
        selected = self.rom.get_filename()
        if not selected:
            raise ValueError('Choose a readable ROM image.')
        cfg['rom'] = 'RISCOS.IMG' if Path(selected) == self.root/'RISCOS.IMG' else selected
        pi4.check(self.root,cfg)
        return cfg

    def commit(self, widget, start):
        try:
            cfg = self.values()
            if start:
                with pi4.acquire(self.root):
                    pass
            pi4.save(self.path,cfg)
        except (ValueError,OSError) as exc:
            alert = Gtk.MessageDialog(transient_for=self,modal=True,
                        message_type=Gtk.MessageType.ERROR,buttons=Gtk.ButtonsType.CLOSE,
                        text='Unable to save these settings')
            alert.format_secondary_text(str(exc))
            alert.run()
            alert.destroy()
            return
        self.start_requested = start
        self.destroy()


def main():
    p = ArgumentParser(description=__doc__)
    p.add_argument('instance',type=Path)
    root=p.parse_args().instance.resolve(strict=True)
    window=Settings(root)
    window.connect('destroy',Gtk.main_quit)
    timer=GLib.timeout_add_seconds(3,window.check_busy)
    window.show_all()
    Gtk.main()
    GLib.source_remove(timer)
    if window.start_requested:
        os.environ['PI4_GUI_ERRORS']='1'
        os.execv(sys.executable,[sys.executable,'-B',str(pi4.HERE/'pi4.py'),str(root)])


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, RuntimeError) as exc:
        raise SystemExit(f'Unable to open settings: {exc}') from exc
