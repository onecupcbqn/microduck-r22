"""Generate an initial 16-byte epoch header from the two-page readback of a new board."""
import argparse, struct, sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'host'))
from hostwire import crc32c

def first_header(pages):
    if pages != b'\xff'*4096:
        raise ValueError('Expected an erased 4096-byte journal readback from a NEW board')
    base=struct.pack('<II',0,0xffffffff)
    return base+struct.pack('<II',crc32c(base),0x544f424d)

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--new-never-commissioned-board',action='store_true',required=True)
    parser.add_argument('readback',type=Path);parser.add_argument('output',type=Path)
    args=parser.parse_args()
    header=first_header(args.readback.read_bytes())
    with args.output.open('xb') as file:file.write(header)
    print('STM32C011F4 first provisioning only: 16 bytes, address 0x08003000')
