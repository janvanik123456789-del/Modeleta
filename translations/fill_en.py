# The program's own command names: translations/cadcat_en.ts holds only the texts that differ from the
# sources (which keep the reference names the tests and scripts use). Run after lupdate.
import html, os, re

RENAMES = {
    'Pad': 'Extrude', 'Pocket': 'Extrude Cut', 'Shaft': 'Revolve', 'Groove': 'Revolve Cut', 'Rib': 'Sweep',
    'Slot': 'Sweep Cut', 'Draft Angle': 'Taper', 'Draft Angle...': 'Taper...', 'Basic Draft': 'Taper',
    'Draft Definition': 'Taper Definition', 'Draft both sides': 'Taper both sides', 'Draft added': 'Taper added',
    'Draft edited': 'Taper edited', 'Draft:': 'Taper:', '&Draft Analysis...': '&Taper Analysis...',
    'Pad Definition': 'Extrude Definition', 'Pocket Definition': 'Extrude Cut Definition',
    'Shaft Definition': 'Revolve Definition', 'Groove Definition': 'Revolve Cut Definition',
    'Rib Definition': 'Sweep Definition', 'Slot Definition': 'Sweep Cut Definition', 'Thin Pad': 'Thin Extrude',
    # the surface commands in the tree
    'Extrude': 'Surface Extrude', 'Revolve': 'Surface Revolve',
}
# Sentences: the names inside them.
WORDS = [('Pocket', 'Extrude Cut'), ('Pad', 'Extrude'), ('Shaft', 'Revolve'), ('Groove', 'Revolve Cut'), ('Slot', 'Sweep Cut')]

path = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cadcat_en.ts')
text = open(path, encoding='utf-8').read()
kept = []

def fill(m):
    source = html.unescape(m.group(1))
    if source in RENAMES:
        new = RENAMES[source]
    else:
        new = source
        if ' ' in source:
            for old, name in WORDS:
                new = re.sub(r'\b%s\b' % old, '\x00%d' % WORDS.index((old, name)), new)
            for i, (old, name) in enumerate(WORDS):
                new = new.replace('\x00%d' % i, name)
    new = re.sub(r'\ba (?=Extrude)', 'an ', new)
    if new == source:
        return '<source>%s</source>%s<translation type="unfinished"></translation>' % (m.group(1), m.group(2))
    kept.append('%s -> %s' % (source, new))
    return '<source>%s</source>%s<translation>%s</translation>' % (m.group(1), m.group(2), html.escape(new, quote=False))

text = re.sub(r'<source>(.*?)</source>(\s*)<translation[^>]*?(?:/>|>.*?</translation>)', fill, text, flags=re.S)
open(path, 'w', encoding='utf-8', newline='\n').write(text)
print(len(kept), 'renamed'); print('\n'.join(kept))
