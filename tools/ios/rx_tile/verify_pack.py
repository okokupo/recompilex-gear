"""Structural check of the matching iOS binaries, without extracting the IPA."""
import hashlib,json,sys,struct,zipfile
from pathlib import PurePosixPath
requirements={
    'libMoltenVK.dylib': [b'vkCmdRxTileV1MVK', b'RX_METAL_PRESENT', b'RX_METAL_BATCH', b'[rxbt-G]',
                         b'kernel void rxUnpack',b'kernel void rxPack',b'kernel void rxToImage',b'kernel void rxFromImage'],
    'libSceVideoOut.prx':[b'[rx-mode]',b'[rx-flip]',b'RX_METAL_PRESENT'],
    'libSceAgcDriver.prx':[b'vkCmdRxTileV1MVK',b'RX_NATIVE_TILE',b'[rx-tile]',b'[rxbt-H]']
}
def check(archive):
    out={}
    with zipfile.ZipFile(archive) as z:
        for name,patterns in requirements.items():
            entries=[e for e in z.infolist() if PurePosixPath(e.filename).parts[-2:]==('Frameworks',name)
                and e.filename.startswith('Payload/') and len(PurePosixPath(e.filename).parts)==4]
            if len(entries)!=1 or not 32<=entries[0].file_size<=256*1024**2:
                raise ValueError(f'wrong component count or size for {name}')
            e=entries[0]
            root=PurePosixPath(e.filename).parts[1]
            if not root.endswith('.app') or root!=out.setdefault('app',root): raise ValueError('mixed app')
            data=z.read(e)
            magic,cpu,sub,filetype=struct.unpack_from('<4I',data)
            if (magic,cpu,filetype)!=(0xfeedfacf,0x100000c,6):
                raise ValueError(f'{name} must be an arm64 Mach-O dynamic library')
            absent=[p.decode() for p in patterns if p not in data]
            if absent: raise ValueError(f'{name} missing {absent}')
            out[name]=hashlib.sha256(data).hexdigest()
    return out
if __name__=='__main__':
    print(json.dumps(check(sys.argv[1]),indent=2))
