"""Writes small sample books for the parser tests into the folder given."""
import os, struct, sys, zipfile, zlib
out = sys.argv[1]; os.makedirs(out, exist_ok=True)
def png(w, h, rgb):
    raw = b"".join(b"\0" + bytes(rgb) * w for _ in range(h))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")
cover = png(200, 300, (200, 40, 40))
box = '<?xml version="1.0"?><container xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>'
def epub(name, meta, items, extra="", files={}):
    with zipfile.ZipFile(f"{out}/{name}", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("mimetype", "application/epub+zip"); z.writestr("META-INF/container.xml", box)
        z.writestr("OEBPS/content.opf", f'<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf" xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:opf="http://www.idpf.org/2007/opf"><metadata>{meta}</metadata><manifest>{items}</manifest><spine><itemref idref="p1"/></spine>{extra}</package>')
        z.writestr("OEBPS/p1.xhtml", '<html><body><p>Hi &nbsp; there<br></p><img src="../OEBPS/img/a%20b.png"/></body></html>')
        for k, v in files.items(): z.writestr(k, v)
epub("meta.epub", '<dc:title>A Real\n  Title</dc:title><dc:creator opf:role="aut">Larkin, Daniel</dc:creator><dc:creator opf:role="trl">Some One</dc:creator><meta name="cover" content="c"/><meta name="calibre:series" content="Set"/><meta name="calibre:series_index" content="3.0"/>', '<item id="c" href="img/a%20b.png" media-type="image/png"/><item id="p1" href="p1.xhtml" media-type="application/xhtml+xml"/>', files={"OEBPS/img/a b.png": cover})
epub("page.epub", '<dc:title>Only a Page</dc:title><dc:creator>Unknown</dc:creator>', '<item id="p1" href="p1.xhtml" media-type="application/xhtml+xml"/>', files={"OEBPS/img/a b.png": cover})
def exth(t, d): return struct.pack(">II", t, len(d) + 8) + d
rec = exth(100, b"Jane Doe") + exth(503, "Mobi Título".encode()) + exth(201, struct.pack(">I", 0))
mobi = b"MOBI" + struct.pack(">III", 232, 2, 65001); mobi += b"\0" * (92 - len(mobi)) ; mobi += struct.pack(">I", 1); mobi += b"\0" * (112 - len(mobi)); mobi += struct.pack(">I", 0x40); mobi += b"\0" * (232 - len(mobi))
r0 = b"\0" * 16 + mobi + b"EXTH" + struct.pack(">II", 12 + len(rec), 3) + rec
start = 78 + 16
open(f"{out}/book.azw3", "wb").write(b"x" * 60 + b"BOOKMOBI" + b"\0" * 8 + struct.pack(">H", 2) + struct.pack(">II", start, 0) + struct.pack(">II", start + len(r0), 0) + r0 + cover)
def pdf(name, pages):
    objs = ["<</Type/Catalog/Pages 2 0 R>>", f"<</Type/Pages/Count {len(pages)}/Kids[{' '.join(f'{3 + i * 2} 0 R' for i in range(len(pages)))}]>>"]
    for i, p in enumerate(pages): objs += [f"<</Type/Page/Parent 2 0 R/MediaBox[0 0 200 300]/Contents {4 + i * 2} 0 R>>", f"<</Length {len(p)}>>stream\n{p}\nendstream"]
    b, at = b"%PDF-1.4\n", []
    for i, o in enumerate(objs): at.append(len(b)); b += f"{i + 1} 0 obj{o}endobj\n".encode()
    x = len(b); b += f"xref\n0 {len(objs) + 1}\n0000000000 65535 f \n".encode() + b"".join(f"{a:010d} 00000 n \n".encode() for a in at) + f"trailer<</Size {len(objs) + 1}/Root 1 0 R>>startxref\n{x}\n%%EOF".encode()
    open(f"{out}/{name}", "wb").write(b)
pdf("second.pdf", ["", "0.8 0.1 0.1 rg 10 10 150 200 re f"]); pdf("blank.pdf", [""])
