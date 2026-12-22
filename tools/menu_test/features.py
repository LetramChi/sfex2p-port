"""Catalogo del port (manifest.toml) como tabla de C++ para menu_test.cpp."""
import sys, tomllib
d = tomllib.load(open(sys.argv[1] + '/mods/preloaded/packages/sfex.port/1.0.0/manifest.toml', 'rb'))
q = lambda s: '"' + str(s).replace('\\', '\\\\').replace('"', '\\"') + '"'
T = {'boolean': 'RECOMP_MOD_OPTION_BOOLEAN', 'integer': 'RECOMP_MOD_OPTION_INTEGER'}
def option(x):
    df = x.get('default', '')
    # como mod_packages.cpp: un booleano sin comillas no se lee y queda en "false"
    df = q('false' if isinstance(df, bool) else df)
    ch = ','.join('{%s,%s}' % (q(c['value']), q(c['label'])) for c in x.get('choice', []))
    return '{%s,%s,%s,%s,%s,%d,%d,%d,{%s},%s}' % (q(x['id']), q(x['label']), q(x.get('description', '')), df,
        T.get(x['type'], 'RECOMP_MOD_OPTION_CHOICE'), x.get('min', 0), x.get('max', 0), x.get('step', 1), ch, df)
print('struct C{const char*v,*l;};struct O{const char*id,*label,*desc,*def;int type;int mn,mx,st;std::vector<C> ch;std::string val;const char*grp="";};'
      'struct F{const char*pkg,*id,*name,*desc,*group;int en;std::vector<O> o;};\nstatic std::vector<F> FS={')
for f in d['feature']:
    if f.get('built_in') and not any(x['feature'] == f['id'] and not x.get('built_in') for x in d['option']): continue
    if f.get('hidden') and not f['default_enabled']: continue
    print('{"sfex.port",%s,%s,%s,%s,%d,{%s}},' % (q(f['id']), q(f['name']), q(f['description']), q(f['group']), f['default_enabled'],
          ','.join(option(x) for x in d.get('option', []) if x['feature'] == f['id'] and not x.get('built_in'))))

# Las paginas Settings del runtime, sin las que esconde game.toml.
import re
R = sys.argv[1]; hidden = set(tomllib.load(open(R + '/game.toml', 'rb'))['runtime'].get('hidden_settings', []))
inc = open(R + '/psxrecomp/runtime/src/launcher_player_settings.inc').read()
hdr = open(R + '/psxrecomp/recompiler/src/player_settings.h').read()
names = dict(re.findall(r'constexpr const char (k\w+)\[\] = "([^"]*)"', hdr))
rows = [re.findall(r'\{"(\w+)","(\w+)","([^"]*)","(\w+)",Player(?:Setting)?Kind::(\w+),([^,]+),([^,]+),("[^"]*"|\w+)(?:,(\w+))?\}', t) for t in (inc, hdr)]
for page in ('General', 'Display', 'PGXP'):
    out = []
    for sec, key, label, pg, kind, lo, hi, ch, head in rows[0] + rows[1]:
        if pg != page or sec + '.' + key in hidden: continue
        vals = ch.strip('"').split(',') if kind == 'Choice' and ch.startswith('"') else ['4x', '8x'] if kind == 'Choice' else []
        ty = {'Boolean': 'RECOMP_MOD_OPTION_BOOLEAN', 'Integer': 'RECOMP_MOD_OPTION_INTEGER', 'Choice': 'RECOMP_MOD_OPTION_CHOICE'}.get(kind, 'RECOMP_MOD_OPTION_TEXT')
        df = q(vals[0] if vals else {'Boolean': 'true', 'Integer': str(int(float(lo)))}.get(kind, '1'))
        out.append('{%s,%s,"",%s,%s,%d,%d,1,{%s},%s,%s}' % (q(sec + '.' + key), q(label), df, ty, int(float(lo)), int(min(float(hi), 1e9)),
            ','.join('{%s,%s}' % (q(v), q(v)) for v in vals), df, q(names.get(head, page))))
    print('{"psx.runtime.settings",%s,%s,"",%s,1,{%s}},' % (q(page.lower()), q(page), q(page), ',\n'.join(out)))
print("""{"psx.integration","input-recording","Input Recording","Support diagnostics.","Diagnostics",0,{}},
};""")
