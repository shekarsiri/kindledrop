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

# For the converter: names of characters, a page that breaks the rules of XML, links, nested chapters, boxes larger than a fragment,
# styles that import others, a picture only an SVG shows, one id for two pages, Windows dashes, and text whose characters cross every piece.
def book(name, spine, pages, toc, extra={}, meta="", files="", pack=zipfile.ZIP_DEFLATED):
    with zipfile.ZipFile(f"{out}/{name}", "w", pack) as z:
        z.writestr("mimetype", "application/epub+zip"); z.writestr("META-INF/container.xml", box)
        items = "".join(f'<item id="{i}" href="{h}" media-type="application/xhtml+xml"/>' for i, h in spine) + files
        z.writestr("OEBPS/content.opf", f'<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf" xmlns:dc="http://purl.org/dc/elements/1.1/" version="3.0"><metadata>{meta}</metadata><manifest>{items}</manifest><spine>{"".join(f'<itemref idref="{i}"/>' for i, _ in spine)}</spine></package>')
        for k, v in {**pages, **toc, **extra}.items(): z.writestr("OEBPS/" + k, v)
head = '<?xml version="1.0" encoding="utf-8"?><!DOCTYPE html PUBLIC "-//W3C//DTD XHTML 1.1//EN" "http://www.w3.org/TR/xhtml11/DTD/xhtml11.dtd"><html xmlns="http://www.w3.org/1999/xhtml"><head><title>x</title><link rel="stylesheet" href="css/a.css"/><style>p { margin: 0 }</style></head>'
long = "".join(f'<p id="n{i}">{i}. “Straße”, naïve — ελληνικά తెలుగు &amp; &lt;tags&gt; &copy;&nbsp;&hellip; <i>word</i> and <a href="two.xhtml#n{(i * 7) % 300}">a link</a>, <a href="#n{(i * 11) % 300}">another</a>.</p>' for i in range(300))
pages = {
    "cover.xhtml": head + '<body><svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink"><image xlink:href="img/c.png" width="9" height="9"/></svg></body></html>',
    "one.xhtml": head + f'<body class="b"><h1 id="top">Chapter One</h1><div class="all"><section id="big">{long}</section></div><p id="end">The end &#150; of it.</p></body></html>',
    "two.xhtml": head + f'<body><h1>Chapter Two</h1>{long}<h2 id="part">A part of two</h2><p style="background: url(img/c.png)">Styled<br/>line</p><p><img src="img/line.png" alt=""/></p><script>no()</script></body></html>',
    "bad.xhtml": '<html><body><h1>Not XML</h1><p>One<p>Two &nbsp; & three<br><img src=img/c.png><b>bold</body>',
    "empty.xhtml": head + "<body></body></html>",
}
nav = {"nav.xhtml": '<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><body><nav epub:type="toc"><ol><li><a href="one.xhtml#top">Chapter One</a></li><li><span>Group</span><ol><li><a href="two.xhtml">Chapter Two</a><ol><li><a href="two.xhtml#part">A part of two</a></li></ol></li><li><a href="bad.xhtml">Not XML</a></li></ol></li></ol></nav></body></html>'}
css = {"css/a.css": '@charset "utf-8"; @import url("b.css"); @font-face { font-family: X; src: url(f.ttf) } h1 { color: red }', "css/b.css": "/* c */ .b { background: url('../img/c.png') }", "img/c.png": cover, "img/line.png": png(300, 12, (20, 20, 20))}
more = '<item id="n" href="nav.xhtml" properties="nav" media-type="application/xhtml+xml"/><item id="c" href="img/c.png" properties="cover-image" media-type="image/png"/>'
book("whole.epub", [("a", "cover.xhtml"), ("b", "one.xhtml"), ("c2", "two.xhtml"), ("same", "bad.xhtml"), ("same", "empty.xhtml")], pages, nav, css, "<dc:title>Whole &amp; “Únique”</dc:title><dc:creator>Ann Author</dc:creator><dc:creator>Bo Writer</dc:creator><dc:language>en</dc:language>", more)
book("plain.epub", [("b", "one.xhtml")], pages, {}, css)
book("locked.epub", [("b", "one.xhtml")], pages, {}, css)
with zipfile.ZipFile(f"{out}/locked.epub", "a") as z: z.writestr("META-INF/rights.xml", "<rights/>")
book("missing.epub", [("b", "one.xhtml"), ("z", "gone.xhtml")], pages, {}, css)
# The same book not packed, so that damage reaches the pages. A small one, to try many.
small = {k: (v.replace(long, long[:9000]) if isinstance(v, str) else v) for k, v in pages.items()}
book("loose.epub", [("a", "cover.xhtml"), ("b", "one.xhtml"), ("c2", "two.xhtml"), ("d", "bad.xhtml")], small, nav, css, "<dc:title>Loose</dc:title>", more, zipfile.ZIP_STORED)
book("cut.epub", [("b", "one.xhtml")], pages, {}, css)
b = bytearray(open(f"{out}/cut.epub", "rb").read()); at = b.rindex(b"OEBPS/one.xhtml") - 46 + 24
b[at:at + 4] = struct.pack("<I", struct.unpack("<I", b[at:at + 4])[0] + 500); open(f"{out}/cut.epub", "wb").write(b)
