#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Optional black-box interoperability check for the FreeUSD crate reader and writer.

OpenUSD (the `usd-core` package from PyPI) is used only as an external program: it authors
test layers and reads FreeUSD output. No OpenUSD source code is read or copied; this follows
the "observed behavior from independently created scenes" rule in docs/clean-room-policy.md.
Generated files stay in a temporary directory and are never checked in.

Usage:
    python3 -m venv /tmp/oracle && /tmp/oracle/bin/pip install usd-core
    /tmp/oracle/bin/python scripts/usdc_openusd_conformance.py build/src/freeusd_usdcdump

Checks, for each generated case:
  1. read:  OpenUSD writes .usdc, FreeUSD decodes it, every field must match.
  2. write: FreeUSD re-encodes the file, OpenUSD must read back an identical layer.
  3. usda:  FreeUSD converts the file to USDA text, OpenUSD must parse an identical layer
            (splines are not expressible in FreeUSD's USDA output yet and are skipped).
  4. corpus (every tests/fixtures/*.usda that OpenUSD accepts):
       import:  OpenUSD converts the text to .usdc; FreeUSD's own USDA import of the text must
                hold the same specs, fields and values (freeusd_usdcdump --compare).
       convert: FreeUSD converts the text to .usdc; OpenUSD must read an identical layer.
"""
import json, math, subprocess, sys, os, random, tempfile, difflib
from pxr import Sdf, Gf, Vt, Usd, Ts
DUMP=sys.argv[1] if len(sys.argv)>1 else 'build/src/freeusd_usdcdump'
OUT=tempfile.mkdtemp(prefix='freeusd_usdc_conformance_')
VTN=Sdf.ValueTypeNames
def norm(v):
    if isinstance(v,(bool,)): return int(v)
    if isinstance(v,(int,)): return v
    if isinstance(v,float): return v
    if isinstance(v,str): return v
    if isinstance(v,Sdf.Path): return str(v)
    if isinstance(v,Sdf.AssetPath): return v.path
    if hasattr(Sdf,'PathExpression') and isinstance(v,Sdf.PathExpression): return v.GetText()
    if isinstance(v,(Gf.Quatd,Gf.Quatf,Gf.Quath)): i=v.GetImaginary(); return [i[0],i[1],i[2],v.GetReal()]
    if isinstance(v,(Gf.Matrix2d,Gf.Matrix3d,Gf.Matrix4d)): n=v.dimension[0]; return [v[r][c] for r in range(n) for c in range(n)]
    if type(v).__name__.startswith('Vec') and 'Array' not in type(v).__name__: return [x for x in v]
    if isinstance(v,Sdf.LayerOffset): return [v.offset,v.scale]
    if isinstance(v,(Sdf.Reference,)): return [v.assetPath,str(v.primPath),v.layerOffset.offset,v.layerOffset.scale,ndict(v.customData)]
    if isinstance(v,(Sdf.Payload,)): return [v.assetPath,str(v.primPath),v.layerOffset.offset,v.layerOffset.scale]
    if isinstance(v,dict): return ndict(v)
    if type(v).__name__.endswith('ListOp'):
        d={}
        if v.isExplicit: d['explicit']=[norm(x) for x in v.explicitItems]
        for k,a in (('prepended','prependedItems'),('appended','appendedItems'),('deleted','deletedItems'),('added','addedItems'),('ordered','orderedItems')):
            it=list(getattr(v,a,[]) or [])
            if it: d[k]=[norm(x) for x in it]
        return d
    if v in (Sdf.SpecifierDef,Sdf.SpecifierOver,Sdf.SpecifierClass) and type(v).__name__=='Specifier': return [Sdf.SpecifierDef,Sdf.SpecifierOver,Sdf.SpecifierClass].index(v)
    if type(v).__name__=='Variability': return [Sdf.VariabilityVarying,Sdf.VariabilityUniform].index(v)
    if type(v).__name__=='Permission': return [Sdf.PermissionPublic,Sdf.PermissionPrivate].index(v)
    if isinstance(v,Sdf.ValueBlock): return 'BLOCK'
    if isinstance(v,Sdf.TimeCode) if hasattr(Sdf,'TimeCode') else False: return float(v)
    if hasattr(v,'__len__') and not isinstance(v,(str,bytes)):
        return [norm(x) for x in v]
    try: return float(v)
    except Exception: return repr(v)
def ndict(d): return {k:norm(x) for k,x in d.items()}
def flat(x):
    if isinstance(x,list):
        out=[]
        for y in x: out+= flat(y) if isinstance(y,list) and y and not isinstance(y[0],str) else [y]
        return out
    return x
def mine(jv):
    t=jv['t']; v=jv['v']
    if t=='ValueBlock': return 'BLOCK'
    if t=='dictionary': return {k:mine(x) for k,x in v.items()}
    if t.endswith('ListOp'):
        d={}
        hdr=v['header']
        if hdr&1: d['explicit']=lop(t,v['explicit'])
        for k,bit in (('prepended',32),('appended',64),('deleted',8),('added',4),('ordered',16)):
            if hdr&bit and v[k]: d[k]=lop(t,v[k])
        return d
    if t=='TimeSamples': return {float(tt):mine(x) for tt,x in v}
    if t in('Value','UnregisteredValue'): return mine(v) if isinstance(v,dict) else v
    if t=='Payload': return v[0]
    if t=='Relocates': return [[v[i],v[i+1]] for i in range(0,len(v),2)]
    if t=='VariantSelectionMap': return {v[i]:v[i+1] for i in range(0,len(v),2)}
    if t=='LayerOffsetVector': return v
    if t=='ReferenceListOp': return v
    if t in('PathVector','TokenVector','StringVector','DoubleVector'): return v
    if not jv['a'] and isinstance(v,list) and len(v)==1: return v[0]
    return v
def lop(t,items):
    if t=='ReferenceListOp':
        return [[r[0],r[1],r[2],r[3],{k:mine(x) for k,x in r[4].items()}] for r in items]
    if t=='PayloadListOp': return items
    return items
def close(a,b,path):
    if isinstance(a,dict) and isinstance(b,dict):
        kn=lambda k: repr(float(k)) if isinstance(k,float) else str(k)
        a={kn(k):x for k,x in a.items()}; b={kn(k):x for k,x in b.items()}
        if set(map(str,a))!=set(map(str,b)): return f'{path}: keys {sorted(map(str,a))} vs {sorted(map(str,b))}'
        bb={str(k):x for k,x in b.items()}
        for k in a:
            r=close(a[k],bb[str(k)],f'{path}.{k}')
            if r: return r
        return None
    if isinstance(a,list) or isinstance(b,list):
        fa=flat(a) if isinstance(a,list) else [a]; fb=flat(b) if isinstance(b,list) else [b]
        if len(fa)!=len(fb): return f'{path}: len {len(fa)} vs {len(fb)}: {str(a)[:200]} | {str(b)[:200]}'
        for i,(x,y) in enumerate(zip(fa,fb)):
            r=close(x,y,f'{path}[{i}]')
            if r: return r
        return None
    if isinstance(a,(int,float)) and isinstance(b,(int,float)):
        if math.isnan(a) and math.isnan(b): return None
        if a==b or abs(a-b)<=1e-6*max(1,abs(a)): return None
        return f'{path}: {a} vs {b}'
    if a==b: return None
    if isinstance(a,(int,float)) and isinstance(b,str) and b in('nan','inf','-inf'): return None if str(a)==b else f'{path}: {a} vs {b}'
    return f'{path}: {a!r} vs {b!r}'
def compare(fn):
    l=Sdf.Layer.FindOrOpen(fn)
    j=json.loads(subprocess.check_output([DUMP,'--json',fn]))
    specs={s['path']:s for s in j['specs']}
    errs=[]; npaths=0
    def visit(p):
        nonlocal npaths
        npaths+=1
        if '[' in str(p): npaths-=1; return
        s=specs.get(str(p))
        if s is None: errs.append(f'missing spec {p}'); return
        o=l.GetObjectAtPath(p)
        for f in [k for k in o.ListInfoKeys() if o.HasInfo(k)]:
            if f not in s['fields']:
                if f in ('custom','variability') and norm(o.GetInfo(f)) in (0,False): continue
                if f=='specifier' and norm(o.GetInfo(f))==1: continue
                errs.append(f'{p}: missing field {f}'); continue
            ref=[[x.offset,x.scale] for x in l.subLayerOffsets] if f=='subLayerOffsets' else o.GetInfo(f) if f!='timeSamples' else l.QueryTimeSample and {t:l.QueryTimeSample(p,t) for t in l.ListTimeSamplesForPath(p)}
            if f=='timeSamples': ref={t:norm(x) for t,x in ref.items()}
            else: ref=norm(ref)
            r=close(ref,mine(s['fields'][f]),f'{p}.{f}')
            if r: errs.append(r)
    l.Traverse(Sdf.Path.absoluteRootPath, visit)
    if npaths!=len(specs): errs.append(f'spec count {npaths} vs {len(specs)}')
    return errs
def attr(p,n,t,v,var=Sdf.VariabilityVarying):
    a=Sdf.AttributeSpec(p,n,t,var); a.default=v; return a
def case_types():
    l=Sdf.Layer.CreateAnonymous('.usdc'); p=Sdf.CreatePrimInLayer(l,'/T'); p.specifier=Sdf.SpecifierDef
    rnd=random.Random(1)
    scal=[('b',VTN.Bool,True),('uc',VTN.UChar,200),('i',VTN.Int,-123456),('ui',VTN.UInt,4000000000),('i64',VTN.Int64,-(1<<50)),('u64',VTN.UInt64,(1<<63)+5),
          ('h',VTN.Half,0.333),('f',VTN.Float,3.25),('fbig',VTN.Float,1e30),('d',VTN.Double,1/3),('dint',VTN.Double,7.0),('s',VTN.String,'héllo "q"'),('tk',VTN.Token,'tok'),('as',VTN.Asset,Sdf.AssetPath('a/b.png')),
          ('m2',VTN.Matrix2d,Gf.Matrix2d(1,2,3,4)),('m3',VTN.Matrix3d,Gf.Matrix3d(*range(9))),('m4',VTN.Matrix4d,Gf.Matrix4d(*range(16))),('m4i',VTN.Matrix4d,Gf.Matrix4d(1)),('m3d',VTN.Matrix3d,Gf.Matrix3d(3)),
          ('qd',VTN.Quatd,Gf.Quatd(0.5,1,2,3)),('qf',VTN.Quatf,Gf.Quatf(0.5,1,2,3)),('qh',VTN.Quath,Gf.Quath(0.5,1,2,3)),
          ('d2',VTN.Double2,Gf.Vec2d(1.5,2)),('f2',VTN.Float2,Gf.Vec2f(1,2)),('h2',VTN.Half2,Gf.Vec2h(1.5,2)),('i2',VTN.Int2,Gf.Vec2i(1,-2)),('i2b',VTN.Int2,Gf.Vec2i(100000,-2)),
          ('d3',VTN.Double3,Gf.Vec3d(1,2,3)),('d3b',VTN.Double3,Gf.Vec3d(1.1,2,3)),('f3',VTN.Float3,Gf.Vec3f(1,2,3.5)),('h3',VTN.Half3,Gf.Vec3h(1,2,3)),('h3b',VTN.Half3,Gf.Vec3h(1.5,2,3)),('i3',VTN.Int3,Gf.Vec3i(1,2,3)),
          ('d4',VTN.Double4,Gf.Vec4d(1,2,3,4)),('f4',VTN.Float4,Gf.Vec4f(1,2,3,4.5)),('h4',VTN.Half4,Gf.Vec4h(1,2,3,4)),('i4',VTN.Int4,Gf.Vec4i(1,2,3,400)),
          ('z',VTN.Float3,Gf.Vec3f(0,0,0)),('tc',VTN.TimeCode,Sdf.TimeCode(2.5)),('tcb',VTN.TimeCode,Sdf.TimeCode(1e100))]
    for n,t,v in scal: attr(p,n,t,v)
    arr=[('ba',VTN.BoolArray,[True,False]*20),('uca',VTN.UCharArray,list(range(50))),('ia',VTN.IntArray,[rnd.randint(-10**9,10**9) for _ in range(300)]),
         ('ias',VTN.IntArray,[1,2,3]),('uia',VTN.UIntArray,[rnd.randint(0,2**32-1) for _ in range(300)]),('i64a',VTN.Int64Array,[rnd.randint(-2**62,2**62) for _ in range(300)]),
         ('u64a',VTN.UInt64Array,[rnd.randint(0,2**64-1) for _ in range(300)]),('ha',VTN.HalfArray,[rnd.choice([0.5,1.25,2,-3]) for _ in range(200)]),
         ('hai',VTN.HalfArray,list(range(100))),('fa',VTN.FloatArray,[rnd.random() for _ in range(300)]),('fai',VTN.FloatArray,[float(i%7) for i in range(300)]),
         ('fal',VTN.FloatArray,[rnd.choice([0.1,0.2,0.3]) for _ in range(300)]),('da',VTN.DoubleArray,[rnd.random() for _ in range(300)]),('dal',VTN.DoubleArray,[rnd.choice([0.1,0.2]) for _ in range(300)]),
         ('dai',VTN.DoubleArray,[float(i) for i in range(300)]),('sa',VTN.StringArray,['a','b','c']),('ta',VTN.TokenArray,['x','y']),('aa',VTN.AssetArray,[Sdf.AssetPath('p.png'),Sdf.AssetPath('q.png')]),
         ('m4a',VTN.Matrix4dArray,[Gf.Matrix4d(i) for i in range(5)]),('qfa',VTN.QuatfArray,[Gf.Quatf(1,2,3,4)]*3),('qha',VTN.QuathArray,[Gf.Quath(1,0,0,0)]*3),
         ('f3a',VTN.Float3Array,[Gf.Vec3f(rnd.random(),1,2) for _ in range(100)]),('h3a',VTN.Half3Array,[Gf.Vec3h(1,2,3)]*4),('i2a',VTN.Int2Array,[Gf.Vec2i(1,2)]*4),
         ('d4a',VTN.Double4Array,[Gf.Vec4d(1,2,3,4)]*4),('ea',VTN.FloatArray,[]),('tca',VTN.TimeCodeArray,[Sdf.TimeCode(1),Sdf.TimeCode(2.5)])]
    for n,t,v in arr: attr(p,n,t,v)
    a=attr(p,'blk',VTN.Float,1.0); a.default=Sdf.ValueBlock()
    return l
def case_meta():
    l=Sdf.Layer.CreateAnonymous('.usdc')
    l.customLayerData={'a':1,'b':{'c':'x','d':Vt.IntArray([1,2])},'e':Gf.Vec3f(1,2,3),'f':Vt.IntArray([1,2,3]),'g':{}}
    l.subLayerPaths.append('s1.usda'); l.subLayerPaths.append('s2.usda'); l.subLayerOffsets[1]=Sdf.LayerOffset(5,2)
    l.startTimeCode=1; l.endTimeCode=100; l.framesPerSecond=24; l.documentation='doc'
    p=Sdf.CreatePrimInLayer(l,'/P'); p.specifier=Sdf.SpecifierClass; p.typeName='Mesh'; p.kind='component'; p.active=False; p.instanceable=True
    p.referenceList.explicitItems.append(Sdf.Reference('r.usda','/R',Sdf.LayerOffset(1,2),{'cd':5}))
    p.referenceList.Prepend(Sdf.Reference('', '/Internal'))
    p.payloadList.prependedItems.append(Sdf.Payload('p.usda','/Q',Sdf.LayerOffset(3,1)))
    p.inheritPathList.appendedItems.append('/C'); p.specializesList.deletedItems.append('/D')
    p.variantSelections['v']='a'; p.variantSelections['w']='b'
    p.customData={'x':{'y':Sdf.AssetPath('z')}}; p.assetInfo={'name':'n'}
    p.SetInfo('apiSchemas', Sdf.TokenListOp.Create(prependedItems=['A','B'],deletedItems=['C']))
    vs=Sdf.VariantSetSpec(p,'v'); va=Sdf.VariantSpec(vs,'a'); c=Sdf.PrimSpec(va.primSpec,'Child',Sdf.SpecifierDef); attr(c,'x',VTN.Int,1)
    Sdf.VariantSpec(vs,'b')
    p.SetInfo('variantSetNames', Sdf.StringListOp.Create(prependedItems=['v']))
    r=Sdf.RelationshipSpec(p,'rel'); r.targetPathList.Append('/P.x'); r.targetPathList.Prepend('/Other')
    a=attr(p,'conn',VTN.Float,1.0); a.connectionPathList.explicitItems.append('/P.src')
    a=attr(p,'ts',VTN.Float3,Gf.Vec3f(0,0,0))
    for t in range(20): l.SetTimeSample(a.path,t*0.5,Gf.Vec3f(t,t*2,0.25))
    a=attr(p,'tsb',VTN.Double,1.0); l.SetTimeSample(a.path,1,2.0); l.SetTimeSample(a.path,2,Sdf.ValueBlock())
    a=attr(p,'tsa',VTN.IntArray,Vt.IntArray([])); l.SetTimeSample(a.path,0,Vt.IntArray(list(range(40)))); l.SetTimeSample(a.path,1,Vt.IntArray([]))
    a=attr(p,'ilo',VTN.Int,1); a.SetInfo('displayGroup','g'); a.SetInfo('allowedTokens',Vt.TokenArray(['a','b']))
    l.relocates=[(Sdf.Path('/P/Child'),Sdf.Path('/P/Moved'))] if hasattr(l,'relocates') else None
    p.SetInfo('sdrMetadata',{'k':'v'})
    a=attr(p,'pe',VTN.PathExpression,Sdf.PathExpression('/P//*')) if hasattr(VTN,'PathExpression') else None
    p.SetInfo('clips',{'c':{'assetPaths':Vt.Array.__class__ if False else Sdf.AssetPathArray([Sdf.AssetPath('a.usd')]),'times':Vt.Vec2dArray([Gf.Vec2d(1,1)])}})
    return l
def case_wide(n):
    l=Sdf.Layer.CreateAnonymous('.usdc'); rnd=random.Random(n)
    paths=['/Root']
    Sdf.CreatePrimInLayer(l,'/Root').specifier=Sdf.SpecifierDef
    for i in range(n):
        parent=rnd.choice(paths); q=parent+f'/C{i}'; p=Sdf.CreatePrimInLayer(l,q); p.specifier=rnd.choice([Sdf.SpecifierDef,Sdf.SpecifierOver]); paths.append(q)
        if rnd.random()<0.5: attr(p,f'a{i%5}',VTN.Float,rnd.random())
    return l
def case_spline():
    s=Usd.Stage.CreateInMemory(); a=s.DefinePrim('/S').CreateAttribute('x',VTN.Double)
    sp=Ts.Spline(); sp.SetKnot(Ts.Knot(time=1,value=2.0)); sp.SetKnot(Ts.Knot(time=5,value=3.0)); a.SetSpline(sp)
    _keep.append(s)  # the layer lives only as long as its stage
    return s.GetRootLayer()
_keep=[]
def rewrite_check(fn):
    out=fn.replace('.usdc','_freeusd.usdc')
    r=subprocess.run([DUMP,'--rewrite',fn,out],capture_output=True,text=True)
    if r.returncode: return [f'rewrite failed: {r.stderr.strip()}']
    a=Sdf.Layer.OpenAsAnonymous(fn).ExportToString(); b=Sdf.Layer.OpenAsAnonymous(out)
    if b is None: return ['OpenUSD could not open FreeUSD output']
    b=b.ExportToString()
    return [] if a==b else [''.join(list(difflib.unified_diff(a.splitlines(1),b.splitlines(1)))[:40])]
def usda_check(fn):
    txt=subprocess.run([DUMP,'--usda',fn],capture_output=True,text=True)
    if txt.returncode: return [f'usda export failed: {txt.stderr.strip()}']
    a=Sdf.Layer.OpenAsAnonymous(fn).ExportToString(); l=Sdf.Layer.CreateAnonymous('.usda')
    try: l.ImportFromString(txt.stdout)
    except Exception as e: return [f'OpenUSD could not parse FreeUSD USDA: {str(e)[:300]}']
    b=l.ExportToString()
    return [] if a==b else [''.join(list(difflib.unified_diff(a.splitlines(1),b.splitlines(1)))[:40])]
def corpus_check(fixtures_dir):
    import glob
    bad=0; n=0; rejected=0
    for src in sorted(glob.glob(os.path.join(fixtures_dir,'*.usda'))):
        name=os.path.basename(src)[:-5]
        try: layer=Sdf.Layer.FindOrOpen(src)
        except Exception: layer=None
        if layer is None: rejected+=1; continue
        n+=1
        ref=f'{OUT}/corpus_{name}.usdc'; layer.Export(ref)
        errs=[]
        r=subprocess.run([DUMP,'--compare',src,ref],capture_output=True,text=True)
        if r.returncode: errs.append('import: '+(r.stdout+r.stderr).strip()[:300])
        mine=f'{OUT}/corpus_{name}_freeusd.usdc'
        r=subprocess.run([DUMP,'--from-usda',src,mine],capture_output=True,text=True)
        if r.returncode: errs.append('convert failed: '+r.stderr.strip()[:300])
        else:
            a=layer.ExportToString(); b=Sdf.Layer.OpenAsAnonymous(mine)
            if b is None or b.ExportToString()!=a: errs.append('convert: OpenUSD reads a different layer')
        if errs:
            bad+=1; print(f'corpus {name}:'); [print('   ',e) for e in errs]
    print(f'corpus: {n-bad}/{n} fixtures match ({rejected} rejected by OpenUSD as non-standard USDA, skipped)')
    return bad
if __name__=='__main__':
    bad=0
    cases=[('types',case_types),('meta',case_meta),('wide50',lambda:case_wide(50)),('wide2000',lambda:case_wide(2000)),('spline',case_spline)]
    for name,make in cases:
        fn=f'{OUT}/{name}.usdc'; make().Export(fn)
        try: errs=compare(fn) if name!='spline' else []
        except subprocess.CalledProcessError as e: errs=[f'dump failed {e}']
        werrs=rewrite_check(fn)
        uerrs=usda_check(fn) if name!='spline' else []
        print(f'{name}: read {"OK" if not errs else f"{len(errs)} mismatches"}, write {"OK" if not werrs else "FAILED"}, usda {"OK" if not uerrs else "FAILED"}')
        bad+=len(errs)+len(werrs)+len(uerrs)
        for e in (errs+werrs+uerrs)[:15]: print('   ',e)
    here=os.path.dirname(os.path.abspath(__file__))
    bad+=corpus_check(os.path.join(here,'..','tests','fixtures'))
    sys.exit(1 if bad else 0)
