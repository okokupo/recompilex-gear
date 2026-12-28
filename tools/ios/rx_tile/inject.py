"""Write only a new MVKImage.mm file, never overwrite the baseline."""
import hashlib
from pathlib import Path
import sys

SHA = '363cbc89ab5a4977868fdcaf2dc09776b6f47c5280ba9cef78e432f8cb9ca1f0'
HEADER = '#import <IOSurface/IOSurfaceRef.h>\n'
OLD = """#if !MVK_OS_SIMULATOR
	[mtlDrawable addPresentedHandler: ^(id<MTLDrawable> mtlDrwbl) {
		endPresentation(presentInfo, signaler, mtlDrwbl.presentedTime * 1.0e9);
	}];"""
NEW = """#if !MVK_OS_SIMULATOR
	const auto rxSeq = RxDrawable::ticket();
	std::uintptr_t rxKey = 0;
	if (rxSeq) {
		lock_guard<mutex> rxLock(_detachmentLock);
		rxKey = reinterpret_cast<std::uintptr_t>(_swapchain);
	}
	[mtlDrawable addPresentedHandler: ^(id<MTLDrawable> mtlDrwbl) {
		const double rxVisible = mtlDrwbl.presentedTime;
		endPresentation(presentInfo, signaler, rxVisible * 1.0e9);
		if (rxSeq) RxDrawable::record(rxKey, rxSeq, rxVisible);
	}];"""

def prepare(data):
    if hashlib.sha256(data).hexdigest() != SHA:
        raise ValueError('unknown MVKImage.mm revision')
    src = data.decode()
    if src.count(HEADER)!=1 or src.count(OLD)!=1:
        raise ValueError('unexpected callback')
    probe = Path(__file__).with_name('probe.hpp').read_text()
    return src.replace(HEADER, HEADER+'\n#if !MVK_OS_SIMULATOR\n'+probe+'\n#endif\n').replace(OLD,NEW)

if __name__=='__main__':
    src, dest = map(Path,sys.argv[1:])
    output = prepare(src.read_bytes())
    with dest.open('xb') as f:
        f.write(output.encode())
