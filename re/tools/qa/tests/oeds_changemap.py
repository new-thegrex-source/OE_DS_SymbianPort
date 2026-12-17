"""Use the keypad from the title screen. Verify that a developer map never
reuses or changes one of the three player campaigns."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import common
from drv import Game


def test(mid):
    g = Game('oeds_changemap_' + str(mid), save=None, args=('--screen', '240x320'))
    data = Path(g.out, 'data')
    try:
        g.wait(5)
        g.tick('down')
        g.tick('select')
        assert g.boot_menu()
        g.wait(24)
        assert g.warp(mid), g.s
        assert (data / 'SaveDataDev').stat().st_size == 230576
        assert not list(data.glob('SaveData[123]'))
        assert not list(data.glob('Config[123]'))
        assert not list(data.glob('*.tmp'))
        g.wait(10)
        print('PASS 3666 -> Change Map', mid, flush=True)
    finally:
        log = g.quit()
    assert not g.p.returncode and not common.sanitizer_errors(log), log[-900:]
    assert 'FileIO' not in log and 'GL error' not in log and 'write failed' not in log, log[-900:]


if __name__ == '__main__':
    for map_id in (6000, 6001, 6003):
        test(map_id)
