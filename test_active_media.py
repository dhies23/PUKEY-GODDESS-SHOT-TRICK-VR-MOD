"""Verify only the ten player skills are shortened, with reversible installation."""
import json
from pathlib import Path
import shutil
import tempfile
from unittest.mock import patch

import fam_session as fs
from art.active_media import PATHS

ROOT = Path(__file__).resolve().parent
folder = ROOT / fs.TableSession.folder
manifest = json.loads((folder/'manifest.json').read_text('utf-8'))
assert manifest['paths']==PATHS and len(set(PATHS))==10
assert manifest['audio'] is False and manifest['frames']==5 and manifest['fps']==24
assert all(p.startswith('Player/T_PLAYER_') and p.endswith('.mp4') for p in PATHS)
assert not any(word in p for word in ('CRIME','PUNISHMENT','BLOODVOMIT','PRAY_SOUL','Fam/') for p in PATHS)
fs.verified_pack(folder,fs.TableSession.files)

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    exe = root/'game/Binaries/Win64/test.exe'
    log = []
    def session():
        return fs.TableSession(exe,root,log.append)
    s = session()
    s.paks.mkdir(parents=True)
    game = s.paks / fs.GAME
    game.write_bytes(b'original game')
    shutil.copytree(folder,s.source)
    manifest['game_utoc_sha256'] = fs.digest(game)
    (s.source/'manifest.json').write_text(json.dumps(manifest),encoding='utf-8')
    with patch.object(fs,'GAME_HASH',fs.digest(game)):
        assert not s.mount(27263398) and not s.mods.exists()
        assert not s.mount(enabled=False) and not s.mods.exists()
        assert s.mount() and s.mount()
        pak = s.mods / fs.TableSession.files[0]
        assert pak.is_file() and s.receipt.exists()
        assert fs.digest(pak)==manifest['files'][pak.name]
        assert s.close() and not pak.exists() and not s.mods.exists()
        # Restart after a crash with [table] off still recovers the old file.
        assert s.mount()
        assert not session().mount(enabled=False)
        assert not s.receipt.exists() and not pak.exists()
        pak.write_bytes(b'external')
        assert not session().mount() and pak.read_bytes()==b'external'
        pak.unlink()
        assert session().mount()
        pak.write_bytes(b'changed')
        assert not session().mount() and pak.read_bytes()==b'changed'
        assert game.read_bytes()==b'original game'
print('PASS 10 isolated skill endpoints, version gating, cleanup, interrupted session, external edits and disabled mode')
