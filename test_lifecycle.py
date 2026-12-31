import json, os, time, tempfile, shutil, subprocess, sys
from pathlib import Path
from unittest.mock import patch, Mock
import vr_boot as boot, frame_runtime, pukevr_pad as p
from test_direct import test_direct

def run():
    test_direct()
    with patch.object(p,'_key',side_effect=[False,True]),patch.object(p,'_game_window',side_effect=AssertionError('idle scan')):
        p._key_state['W']=True
        p._drive_keys(0,0)
        assert p._key_state['W']
        p._drive_keys(0,0)
        assert not p._key_state['W']
    print('PASS failed key-up retried, no idle game scans')
    with tempfile.TemporaryDirectory() as td:
        root=Path(td)
        for n in ['build','out','log']:(root/n).mkdir()
        for n in ['PukeVRInput.exe','PukeVR.exe']:shutil.copy2(Path('build/dist')/n,root/n)
        shutil.copy2('build/PukeVRHands072.exe',root/'build')
        shutil.copytree('frame_input',root/'frame_input')
        shutil.copytree('fam',root/'fam')
        shutil.copytree('active',root/'active')
        shutil.copytree('prompts',root/'prompts')
        subprocess.run([str(root/'PukeVRInput.exe'),'--check-runtime'],check=True,timeout=15)
        subprocess.run([str(root/'PukeVR.exe'),'--check-paths'],check=True,timeout=15)
        info=json.loads((root/'path_check.json').read_text(encoding='utf-8'))
        assert info['steam_build'] in (27263398,27430232)
        assert info['fam_compatible'] == (info['steam_build']==27430232), info
        if info['fam_compatible']:
            from fam_session import FamSession, GAME
            origin=FamSession(info['game'],root,print)
            scratch=FamSession(root/'scratch/Binaries/Win64/test.exe',root,print)
            scratch.paks.mkdir(parents=True)
            shutil.copy2(origin.paks/GAME,scratch.paks/GAME)
            assert info['fam_enabled'] == (not (root/'fam/disabled').exists())
            if not info['fam_enabled']:
                assert not scratch.mount(info['steam_build']) and not scratch.mods.exists()
                (root/'fam/disabled').unlink()  # exercise the launcher's optional character toggle in the sandbox
            from fam_session import TableSession, PromptSession
            test_game=root/'scratch/Binaries/Win64/test.exe'
            active=TableSession(test_game,root,print)
            prompt=PromptSession(test_game,root,print)
            assert active.mount(info['steam_build'])
            assert prompt.mount(info['steam_build'])
            assert scratch.mount(info['steam_build'])
            assert all((session.mods/session.files[0]).is_file() for session in (scratch,active,prompt))
            assert scratch.close() and (active.mods/active.files[0]).is_file() and (prompt.mods/prompt.files[0]).is_file()
            assert prompt.close() and (active.mods/active.files[0]).is_file() and not (prompt.mods/prompt.files[0]).exists()
            assert active.close() and not scratch.mods.exists()
            print('PASS real character, table and prompt packs mounted together and removed independently in scratch tree')
        from game_paths import EXE_NAME
        bad=root/EXE_NAME
        bad.write_bytes(b'MZ')
        env=dict(os.environ, PUKEVR_GAME_DIR=str(root))
        result=subprocess.run([str(root/'PukeVR.exe'),'--check-paths'],env=env,timeout=15)
        assert result.returncode==2 and json.loads((root/'path_check.json').read_text(encoding='utf-8'))['steam_build'] is None
        print('PASS packaged launcher identifies build',info['steam_build'],'and rejects invalid image')
        with patch.multiple(boot,ROOT=td,OUT=str(root/'out'),PAD_FLAG=str(root/'pad_on'),MODE_FILE=str(root/'out/mode'),TIMELINE=str(root/'out/timeline')):
            retry=boot.Boot()
            with patch.object(retry,'game_pids',return_value=[]),patch.object(retry,'_launch_once',return_value=False) as attempt,patch.object(retry._stop,'wait') as wait:
                retry.run()
                assert attempt.call_count==2
                wait.assert_called_once_with(2.0)
                assert sum('retrying once' in msg for msg in retry._lines)==1
            cancel=boot.Boot()
            def stop_while_checking(strict):
                cancel._stop.set()
                return []
            with patch.object(cancel,'game_pids',side_effect=stop_while_checking),patch.object(cancel,'write_flags') as flags:
                cancel.run()
                flags.assert_not_called()
                assert not cancel._game and not cancel._pre
            print('PASS single retry and shutdown during startup')
            for lock, running in [(258, []), (0, [1234])]:
                other=boot.Boot()
                with patch('win32event.WaitForSingleObject',return_value=lock) if lock else patch.object(other,'game_pids',return_value=running), \
                     patch.object(other,'_launch_once') as launch, patch.object(other,'clean_flags') as clean, \
                     patch.object(other,'kill_game') as kill:
                    other.run()
                    other.stop()
                    launch.assert_not_called()
                    clean.assert_not_called()
                    kill.assert_not_called()
            print('PASS duplicate launcher and existing game left untouched')
            with patch.dict(os.environ,PUKEVR_GAME_DIR=str(root)),patch.object(boot.Boot,'kill_game') as kill:
                invalid=boot.Boot()
                invalid.run()
                invalid.stop()
                kill.assert_not_called()
                assert not invalid._game and not invalid._pre
            if '--offline' in sys.argv:
                print('SKIP live helper and SteamVR session: offline build')
                return
            b=boot.Boot(say=print)
            b._pre=subprocess.Popen([sys.executable,'-c','import time;time.sleep(45)'])
            try:
                b.start_pad()
                proc=b._pad
                b.frame_input=frame_runtime.start_frame(root,b._pre.pid,b.say)
                first=b.frame_input
                time.sleep(2)
                assert proc.poll() is None and (root/'out/pukevr_pad.pid').is_file()
                print('PASS packaged helper alive, game path found')
                if first.poll()==3:
                    b._check_input()
                    second=b.frame_input
                    assert second.pid!=first.pid
                    time.sleep(.4)
                    b._check_input()
                    assert b.frame_input is second
                    time.sleep(2.8)
                    b._check_input()
                    if second.poll()==3:
                        assert b.frame_input.pid!=second.pid
                        print('PASS real OpenVR unavailable, timed retry with preserved log')
                print((root/'log/frame.log').read_text()[-500:])
                alive=Mock()
                alive.poll.return_value=None
                with patch.object(b,'frame_input',alive),patch.object(b,'_next_input_check',0):
                    b._retry_notice=True
                    b._check_input()
                    assert not b._retry_notice
            finally:
                b._close_session()
            assert proc.wait(timeout=4)==0 and not (root/'pad_on').exists()
            assert b._pre.poll() is not None and b.frame_input.poll() is not None
            print('PASS clean shutdown, no helper left')
if __name__=='__main__':run()
