"""Check the legacy viewer's sample API using the actual release's generated address layout."""
import json
import struct
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "host/pose_viewer"))
from probe import Probe


def check(layout):
    fields = layout["offsets"]
    first = fields["imu_seq"]
    axes = (-106, 70, 10910, 30, -90, 58)
    def sample(seq, stamp=215, valid=1):
        b = bytearray(100)
        struct.pack_into("<II", b, fields["imu_seq"], seq, stamp)
        struct.pack_into("<6h", b, fields["acc"], *axes)
        b[fields["imu_valid"]] = valid
        return b
    class Mock(Probe):
        def __init__(self):
            self.lifecycle = layout
            self.last_seq = 8
            self.reads = []
            self.now = 220
        def word(self, address):
            assert address == layout["ticks_ms"]
            return self.now
        def block(self, address, length):
            assert address == layout["address"]+first and length % 4 == 0
            return self.reads.pop(0)[first:first+length]
    p = Mock()
    p.reads = [sample(9)]*2
    fault, value = p.sample()
    assert fault == 0 and value[:4] == (9, 215, axes, 5) and not p.reads
    p.reads = [sample(9)]
    assert p.sample()[1] is None
    p.reads = [sample(10), sample(11)]
    assert p.sample()[1] is None
    p.reads = [sample(11, valid=0)]
    assert p.sample()[1] is None
    p.now = 550
    p.reads = [sample(12)]*2
    assert p.sample()[1] is None
    print("PASS same viewer sample API, coherent live axes, dedup, torn/invalid/stale rejection")

if __name__ == "__main__":
    check(json.loads(Path(sys.argv[1]).read_text()))
