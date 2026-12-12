import bpy
from mathutils import Vector

svg_path = r"E:\dammy\第一轮针线盒模型参考.svg"
png_path = r"E:\dammy\针线盒示意图.png"

bpy.ops.object.select_all(action="SELECT")
bpy.ops.object.delete(use_global=False)
bpy.ops.import_curve.svg(filepath=svg_path)
curves = [obj for obj in bpy.context.scene.objects if obj.type == "CURVE"]
points = [obj.matrix_world @ Vector(corner) for obj in curves for corner in obj.bound_box]
lo = Vector(tuple(min(p[i] for p in points) for i in range(3)))
hi = Vector(tuple(max(p[i] for p in points) for i in range(3)))
center = (lo + hi) * 0.5
width, height = hi.x - lo.x, hi.y - lo.y

scene = bpy.context.scene
camera_data = bpy.data.cameras.new("ReferenceCamera")
camera = bpy.data.objects.new("ReferenceCamera", camera_data)
scene.collection.objects.link(camera)
camera.location = (center.x, center.y, 5)
camera.rotation_euler = (0, 0, 0)
camera_data.type = "ORTHO"
camera_data.ortho_scale = width * 1.002
scene.camera = camera
scene.render.engine = "BLENDER_EEVEE"
scene.render.resolution_x = 1600
scene.render.resolution_y = 1000
scene.render.resolution_percentage = 100
scene.render.image_settings.file_format = "PNG"
scene.render.image_settings.color_mode = "RGBA"
scene.render.film_transparent = False
scene.view_settings.view_transform = "Standard"
scene.view_settings.look = "Medium High Contrast"
scene.render.filepath = png_path
scene.camera.data.lens = 50
bpy.ops.render.render(write_still=True)
