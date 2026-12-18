"""Discover launchers from the sandbox, never the user's host desktop."""
import json
import shutil
from pathlib import Path

# These apps support extra verification. Every other launcher uses normal GUI input.
ADAPTERS = {'libreoffice-writer.desktop': 'Writer', 'libreoffice-calc.desktop': 'Calc',
            'chromium.desktop': 'Browser', 'folio.desktop': 'Files'}


def installed():
    from gi.repository import Gio

    entries = {}
    for app in Gio.AppInfo.get_all():
        path = app.get_filename()
        if (not path or not Path(path).is_relative_to('/usr/share/applications')
                or app.get_is_hidden() or app.get_nodisplay() or app.get_boolean('Terminal')
                or not app.get_executable() or not shutil.which(app.get_executable())):
            continue
        entries[app.get_id()] = app
    return entries


def list_apps():
    return {key: entry.get_name() for key, entry in sorted(installed().items())}


if __name__ == '__main__':
    print(json.dumps(list_apps()))
