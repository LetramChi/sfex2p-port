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
print('struct C{const char*v,*l;};struct O{const char*id,*label,*desc,*def;int type;int mn,mx,st;std::vector<C> ch;std::string val;};'
      'struct F{const char*pkg,*id,*name,*desc,*group;int en;std::vector<O> o;};\nstatic std::vector<F> FS={')
for f in d['feature']:
    print('{"sfex.port",%s,%s,%s,%s,%d,{%s}},' % (q(f['id']), q(f['name']), q(f['description']), q(f['group']), f['default_enabled'],
          ','.join(option(x) for x in d.get('option', []) if x['feature'] == f['id'])))
print('''{"psx.runtime.settings","display","Display","","Display",1,{{"video.fmv_filter","Movie filter","How movies are scaled.","nearest",RECOMP_MOD_OPTION_CHOICE,0,0,1,{{"nearest","Nearest"},{"bicubic","Bicubic"}},"nearest"},{"video.bloom","Bloom","Glow.","0",RECOMP_MOD_OPTION_INTEGER,0,100,5,{},"0"}}},
{"psx.integration","input-recording","Input Recording","Support diagnostics.","Diagnostics",0,{}},
};''')
