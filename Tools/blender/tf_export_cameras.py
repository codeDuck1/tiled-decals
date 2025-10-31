# 
# 
# Copyright (c) 2017-2025 The Forge Interactive Inc.
# 
# This file is part of The-Forge
# (see https://github.com/ConfettiFX/The-Forge).
# 
# Licensed to the Apache Software Foundation (ASF) under one
# or more contributor license agreements.  See the NOTICE file
# distributed with this work for additional information
# regarding copyright ownership.  The ASF licenses this file
# to you under the Apache License, Version 2.0 (the
# "License"); you may not use this file except in compliance
# with the License.  You may obtain a copy of the License at
# 
#   http://www.apache.org/licenses/LICENSE-2.0
# 
# Unless required by applicable law or agreed to in writing,
# software distributed under the License is distributed on an
# "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
# KIND, either express or implied.  See the License for the
# specific language governing permissions and limitations
# under the License.
# 

import bpy
import mathutils
import logging
from math import radians
from bpy.props import StringProperty, IntProperty, BoolProperty
from bpy_extras.io_utils import ExportHelper

bl_info = {
    "name": "Export Camera Path",
    "author": "TheForge",
    "version": (1, 0),
    "blender": (2, 80, 0),
    "location": "File > Export > TF:CameraPath",
    "description": "Export Cameras path for TheForge runtime",
    "category": "Import-Export",
}

def selection_error(self, context):
    layout = self.layout
    layout.label(text="camera not selected")
    logging.error("camera not selected")

def export_cameras(context, fh, frame_start, frame_end, only_selected=False):
    # could extend it further with obj_data.path_resolve(attr)
    # "lens", "shift_x", "shift_y", "dof.focus_distance", "clip_start", "clip_end"

    fw = fh.write
    scene = bpy.context.scene
    cameras = []

    for obj in scene.objects:
        if only_selected and not obj.select_get():
            continue
        if obj.type != 'CAMERA':
            continue
        cameras.append((obj, obj.data))

    if len(cameras) == 0:
        bpy.context.window_manager.popup_menu(selection_error, title="Error", icon='ERROR')

    frame_range = range(frame_start, frame_end + 1)
    frame_count = frame_end - frame_start + 1
    fw("%d\n" % frame_count)

    markers = scene.timeline_markers
    marker_index = 0
    marker_count = len(markers)
    currentMarker = markers[marker_index] if marker_index < marker_count else None

    for f in frame_range:
        scene.frame_set(f)
        for obj, obj_data in cameras:
            matrix = obj.matrix_world.copy()
            position = matrix.to_translation()
            remap = mathutils.Matrix((
                (1, 0, 0, 0),
                (0, 0, 1, 0),  # y axis
                (0, -1, 0, 0), # z axis
                (0, 0, 0, 1),
            ))
            updated_matrix = remap @ matrix
            fw("%r, %r, %r\n" % (position.x, position.z, -position.y))
            fw("%r, %r, %r\n" % updated_matrix.to_euler()[:])
            if currentMarker != None and currentMarker.frame == f:
                fw("marker: %s\n" % currentMarker.name)
                marker_index += 1
                currentMarker = markers[marker_index] if marker_index < marker_count else None

class TFCameraExporter(bpy.types.Operator, ExportHelper):
    """Export camera path to TheForge runtime format"""
    bl_idname = "tf_animation.cameras"
    bl_label = "TheForge ExportCamera"

    filename_ext = ".txt"
    filter_glob: StringProperty(default="*.txt", options={'HIDDEN'})

    frame_start: IntProperty(name="Start Frame",
            description="Start frame for export",
            default=1, min=1, max=300000)
    frame_end: IntProperty(name="End Frame",
            description="End frame for export",
            default=250, min=1, max=300000)
    only_selected: BoolProperty(name="Only Selected",
            default=True)

    def execute(self, context):
        with open(self.filepath, 'w', encoding='utf-8') as fh:
            export_cameras(context, fh, self.frame_start, self.frame_end, self.only_selected)
        return {'FINISHED'}

    def invoke(self, context, event):
        self.frame_start = context.scene.frame_start
        self.frame_end = context.scene.frame_end

        wm = context.window_manager
        wm.fileselect_add(self)
        return {'RUNNING_MODAL'}


def menu_export(self, context):
    import os
    default_path = os.path.splitext(bpy.data.filepath)[0] + ".txt"
    self.layout.operator(TFCameraExporter.bl_idname, text="TheForge | CameraPath(.txt)").filepath = default_path


def register():
    bpy.utils.register_class(TFCameraExporter)
    bpy.types.TOPBAR_MT_file_export.append(menu_export)


def unregister():
    bpy.utils.unregister_class(TFCameraExporter)
    bpy.types.TOPBAR_MT_file_export.remove(menu_export)


if __name__ == "__main__":
    register()
