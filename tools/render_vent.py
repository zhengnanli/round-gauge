"""Render the gauge beside an air vent. The car is not a real one.

blender -b --factory-startup -P tools/render_vent.py -- SCREEN.png OUT.png WIDTH SAMPLES wide|close
"""
import bpy, math, sys, random
from mathutils import Vector
a=sys.argv[sys.argv.index('--')+1:]; screen,out,W,SPP=a[0],a[1],int(a[2]),int(a[3])
bpy.ops.wm.read_factory_settings(use_empty=True); sc=bpy.context.scene; random.seed(4)
def mat(name,color,rough=.5,metal=0,coat=0,bump=None,emit=None,strength=0):
    m=bpy.data.materials.new(name); m.use_nodes=True; n=m.node_tree.nodes; l=m.node_tree.links; b=n['Principled BSDF']
    b.inputs['Base Color'].default_value=(*color,1); b.inputs['Roughness'].default_value=rough; b.inputs['Metallic'].default_value=metal; b.inputs['Coat Weight'].default_value=coat
    if emit: b.inputs['Emission Color'].default_value=(*emit,1); b.inputs['Emission Strength'].default_value=strength
    if bump:
        co=n.new('ShaderNodeTexCoord'); v=n.new('ShaderNodeTexVoronoi'); v.inputs['Scale'].default_value=bump[0]; bp=n.new('ShaderNodeBump'); bp.inputs['Strength'].default_value=bump[1]; bp.inputs['Distance'].default_value=.03
        l.new(co.outputs['Object'],v.inputs['Vector']); l.new(v.outputs['Distance'],bp.inputs['Height']); l.new(bp.outputs['Normal'],b.inputs['Normal'])
    return m
def smooth(o,bev=0,seg=4):
    if bev: x=o.modifiers.new('b','BEVEL'); x.width=bev; x.segments=seg; x.limit_method='ANGLE'
    for p in o.data.polygons: p.use_smooth=True
    x=o.modifiers.new('w','WEIGHTED_NORMAL'); x.keep_sharp=False
    return o
def box(loc,size,m,bev=.05,rot=(0,0,0)):
    bpy.ops.mesh.primitive_cube_add(size=1,location=loc,rotation=rot); o=bpy.context.object; o.scale=size; bpy.ops.object.transform_apply(location=False,rotation=False,scale=True); o.data.materials.append(m); return smooth(o,bev)
def lathe(center,profile,m,steps=160): # profile: (radius, y) ; axis along -Y
    vs=[];fs=[];n=len(profile)
    for i in range(steps):
        t=2*math.pi*i/steps
        for r,y in profile: vs.append((center[0]+r*math.cos(t),center[1]+y,center[2]+r*math.sin(t)))
    for i in range(steps):
        for j in range(n-1): p=i*n+j; q=((i+1)%steps)*n+j; fs.append((p,p+1,q+1,q))
    me=bpy.data.meshes.new('l'); me.from_pydata(vs,[],fs); me.update(); o=bpy.data.objects.new('l',me); sc.collection.objects.link(o); me.materials.append(m)
    bpy.context.view_layer.objects.active=o; o.select_set(True); bpy.ops.object.mode_set(mode='EDIT'); bpy.ops.mesh.select_all(action='SELECT'); bpy.ops.mesh.normals_make_consistent(inside=False); bpy.ops.object.mode_set(mode='OBJECT'); o.select_set(False)
    for p in me.polygons: p.use_smooth=True
    e=o.modifiers.new('e','EDGE_SPLIT'); e.split_angle=math.radians(40); return o
leather=mat('leather',(.018,.019,.023),.52,bump=(9,.35)); pad=mat('pad',(.012,.0125,.016),.6,bump=(9,.4))
alu=mat('alu',(.42,.43,.46),.32,1); chrome=mat('satin',(.62,.63,.66),.2,1); black=mat('black',(.008,.008,.01),.35); slat=mat('slat',(.02,.021,.025),.38)
void=mat('void',(.001,.001,.001),.9); body=mat('body',(.02,.021,.024),.3,.9); thread=mat('thread',(.75,.16,.05),.6)
# dashboard
box((0,1.5,-7.6),(60,3,9.4),leather,.5); box((0,1.75,0),(60,3,8.2),alu if False else mat('trim',(.03,.031,.036),.28,.6,.4),.25)
box((0,.0,-3.55),(60,.5,.16),chrome,.05); box((0,.0,4.05),(60,.5,.16),chrome,.05)
box((0,3.4,5.7),(60,7.4,3.4),pad,1.1)
box((0,.12,-3.78),(60,.2,.07),mat('glow',(0,0,0),emit=(1,.12,.45),strength=9),.02) # ambient light
for i in range(-46,47): box((i*.62,-.33,5.2),(.36,.07,.075),thread,.03,(0,.0,0))
# vents: rings, vanes, knob
def vent(cx,cz,R):
    lathe((cx,0,cz),[(R*.80,.6),(R*.83,-.55),(R*.88,-.95),(R*.95,-1.02),(R,-.85),(R*1.02,-.3),(R*1.02,.6)],chrome)
    lathe((cx,0,cz),[(R*.60,1.4),(R*.78,.2),(R*.82,-.62),(R*.845,-.7)],black)
    lathe((cx,0,cz),[(0.001,.45),(R*.8,.45)],void)
    for k in range(-3,4):
        z=k*R*.215; w=2*math.sqrt(max((R*.79)**2-z*z,0)); box((cx,-.12,cz+z),(w,.95,.1),slat,.045,(math.radians(-16),0,0))
    for k in (-1,0,1): box((cx+k*R*.38,.2,cz),(.08,.4,2*math.sqrt((R*.77)**2-(k*R*.38)**2)),slat,.03)
    box((cx,-.62,cz),(.95,.28,.42),black,.1); box((cx,-.77,cz),(.6,.03,.07),chrome,.012)
vent(-4.9,.25,3.45); vent(-14.4,.25,3.45)
# the gauge, on a small arm from the vent
G=(3.55,-1.55,.25); R=2.75
lathe(G,[(0.001,1.0),(R*.86,1.0),(R*.97,.8),(R,.5),(R,-.35),(R*.985,-.47),(R*.955,-.5),(R*.94,-.47),(R*.935,-.40)],body)
lathe(G,[(R*1.003,.12),(R*1.012,.09),(R*1.012,-.0),(R*1.003,-.03)],mat('ring',(.8,.25,.06),.3,1))
box((-.35,-.75,.25),(3.0,.35,.55),body,.12,(0,0,math.radians(-9))); lathe((G[0],0,G[2]),[(1.0,.4),(1.0,-.6)],body)
box((G[0]+R*1.0,-1.3,G[2]+.62),(.12,.36,.5),alu,.05,(0,math.radians(-13),0)); box((G[0]+R*1.0,-1.3,G[2]-.62),(.12,.36,.5),alu,.05,(0,math.radians(13),0))
# screen
me=bpy.data.meshes.new('s'); n=128; r=R*.925; vs=[(0,0,0)]+[(r*math.cos(2*math.pi*i/n),0,r*math.sin(2*math.pi*i/n)) for i in range(n)]
me.from_pydata(vs,[],[(0,1+(i+1)%n,1+i) for i in range(n)]); uv=me.uv_layers.new()
for lp in me.loops: v=vs[lp.vertex_index]; uv.data[lp.index].uv=(.5+v[0]/r*.5,.5+v[2]/r*.5)
o=bpy.data.objects.new('s',me); o.location=(G[0],G[1]-.41,G[2]); sc.collection.objects.link(o)
m=bpy.data.materials.new('scr'); m.use_nodes=True; N=m.node_tree.nodes; L=m.node_tree.links; b=N['Principled BSDF']; t=N.new('ShaderNodeTexImage'); t.image=bpy.data.images.load(screen); t.extension='EXTEND'
b.inputs['Base Color'].default_value=(0,0,0,1); b.inputs['Roughness'].default_value=.06; b.inputs['Specular IOR Level'].default_value=.35; b.inputs['Emission Strength'].default_value=1.25; L.new(t.outputs['Color'],b.inputs['Emission Color']); me.materials.append(m)
# evening behind the windshield, out of focus
w=bpy.data.worlds.new('w'); sc.world=w; w.use_nodes=True; w.node_tree.nodes['Background'].inputs[0].default_value=(.05,.045,.09,1); w.node_tree.nodes['Background'].inputs[1].default_value=.55
sky=bpy.data.materials.new('sky'); sky.use_nodes=True; N=sky.node_tree.nodes; L=sky.node_tree.links; N.clear(); u=N.new('ShaderNodeTexCoord'); s=N.new('ShaderNodeSeparateXYZ'); c=N.new('ShaderNodeValToRGB'); e=N.new('ShaderNodeEmission'); ou=N.new('ShaderNodeOutputMaterial')
L.new(u.outputs['Generated'],s.inputs[0]); L.new(s.outputs['Y'],c.inputs[0]); L.new(c.outputs[0],e.inputs[0]); L.new(e.outputs[0],ou.inputs[0]); e.inputs[1].default_value=.34
cr=c.color_ramp; cr.elements[0].position=.335; cr.elements[0].color=(1,.30,.07,1); cr.elements[1].position=.47; cr.elements[1].color=(.02,.02,.09,1); x=cr.elements.new(.39); x.color=(.5,.07,.22,1)
bpy.ops.mesh.primitive_plane_add(size=1,location=(0,90,22),rotation=(math.pi/2,0,0)); p=bpy.context.object; p.scale=(170,70,1); p.data.materials.append(sky)
cols=[(1,.55,.2),(1,.25,.1),(1,.8,.5),(.3,.6,1),(1,.15,.3)]
for i in range(46):
    q=random.choice(cols); bpy.ops.mesh.primitive_uv_sphere_add(segments=12,ring_count=8,radius=random.uniform(.15,.4),location=(random.uniform(-50,50),random.uniform(65,85),random.gauss(12.6,.9))); bpy.context.object.data.materials.append(mat('l%d'%i,(0,0,0),emit=q,strength=random.uniform(9,26)))
def area(loc,tgt,size,power,col):
    d=bpy.data.lights.new('a','AREA'); d.shape='RECTANGLE'; d.size,d.size_y=size; d.energy=power; d.color=col; o=bpy.data.objects.new('a',d); o.location=loc; o.rotation_euler=(Vector(tgt)-Vector(loc)).to_track_quat('-Z','Y').to_euler(); sc.collection.objects.link(o); o.visible_camera=False
area((-14,-14,16),(0,0,0),(16,5),3600,(.62,.75,1)); area((20,-9,9),(2,0,0),(5,12),2300,(1,.55,.3)); area((0,-20,-12),(0,0,-2),(24,3),420,(1,.3,.6))
cam=bpy.data.cameras.new('c'); cam.lens=54; co=bpy.data.objects.new('c',cam); close=a[4]=='close'; cam.lens=78 if close else 50; co.location=(9.5,-29,5.2) if close else (6.5,-33,7.6); tg=Vector((1.1,0,.75) if close else (-.4,0,2.6)); co.rotation_euler=(tg-co.location).to_track_quat('-Z','Y').to_euler(); sc.collection.objects.link(co); sc.camera=co
cam.dof.use_dof=True; cam.dof.focus_distance=(Vector((G[0],G[1]-.4,G[2]))-co.location).length; cam.dof.aperture_fstop=.13
sc.render.engine='CYCLES'; sc.cycles.samples=SPP; sc.cycles.use_denoising=True; sc.cycles.device='CPU'; sc.render.threads_mode='FIXED'; sc.render.threads=10
sc.render.resolution_x=W; sc.render.resolution_y=int(W*9/16); sc.render.resolution_percentage=100; sc.view_settings.view_transform='Standard'; sc.view_settings.look='None'
sc.render.image_settings.file_format='PNG'; sc.render.filepath=out; bpy.ops.render.render(write_still=True)
