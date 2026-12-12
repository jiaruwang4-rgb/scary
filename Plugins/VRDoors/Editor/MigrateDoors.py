"""Replace the apartment's legacy door actors. Defaults to a read-only survey."""

import gc
import os
import shutil
from datetime import datetime
from pathlib import Path

import unreal as ue


MAP_ROOT = '/Game/HorrorApartment/Maps/'
MAPS = {'L_ROUND1': 5, 'L_ROUND2': 5, 'L_ROUND3': 5}
PUZZLE_PATH = '/Game/HorrorApartment/Blueprint/DesktopPreview/BP_SewingDesktopPreview'
DOOR_BLUEPRINTS = ('/Game/BP_Round1Door', '/Game/HorrorApartment/Blueprint/BP_ManualRoomDoor')
DOOR_CLASS_PATH = '/Script/VRDoors.VRHingedDoor'
LEGACY_CLASSES = ('BP_Round1Door_C', 'BP_ManualRoomDoor_C')
PROJECT = Path(ue.Paths.project_dir()).resolve()
ACTORS = ue.get_editor_subsystem(ue.EditorActorSubsystem)
LEVELS = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
BLUEPRINTS = ue.BlueprintEditorLibrary
PINS = ue.BlueprintGraphPinLibrary
ASSETS = ue.EditorAssetLibrary


def load_map(name):
    assert LEVELS.load_level(MAP_ROOT + name), name
    return list(ACTORS.get_all_level_actors())


def legacy_doors(actors):
    return [actor for actor in actors if actor.get_class().get_name() in LEGACY_CLASSES]


def find_exit(doors):
    exits = [door for door in doors if door.actor_has_tag('Round1Exit')]
    assert len(exits) == 1, f'Expected one Round 1 exit, found {len(exits)}'
    return exits[0]


def survey():
    counts = {}
    for name, expected in MAPS.items():
        actors = load_map(name)
        old = legacy_doors(actors)
        native = [actor for actor in actors if actor.get_class().get_name() == 'VRHingedDoor']
        assert (len(old), len(native)) in ((expected, 0), (0, expected)), (name, len(old), len(native))
        assert all(door.static_mesh_component.static_mesh for door in old + native), name
        if name == 'L_ROUND1':
            find_exit(old + native)
            assert sum(actor.get_class().get_name() == 'BP_SewingDesktopPreview_C' for actor in actors) == 1
        counts[name] = len(old)
        ue.log(f'VRDoor migration survey: {name}: {len(old)} legacy, {len(native)} native.')
    return counts


def checked_wire(output, target):
    assert PINS.try_create_connection(output, target), (PINS.get_pin_name(output), PINS.get_pin_name(target))


def checked_literal(node, name, value):
    assert PINS.set_pin_value(BLUEPRINTS.find_input_pin(node, name), value), (node.get_name(), name, value)


def rewire_puzzle(door_class, path, finder_path, finder, finder_output, lock_function, lock_parameter, unlock_function, save):
    puzzle = ue.load_asset(PUZZLE_PATH)
    graph = BLUEPRINTS.find_event_graph(puzzle)
    editor = ue.BlueprintGraphEditor.get_graph_editor(graph)

    def node(name):
        result = ue.find_object(graph, name)
        assert result, name
        return result

    find_start = node('K2Node_CallFunction_909')
    found_branch = node('K2Node_IfThenElse_0')
    start_branch = node('K2Node_IfThenElse_933')
    after_start_lock = node('K2Node_CallFunction_942')
    solved_flag = node('K2Node_VariableSet_1275')
    after_unlock = node('K2Node_CallFunction_1283')

    obsolete = [node(name) for name in ('K2Node_VariableSet_938', 'K2Node_VariableSet_1', 'K2Node_CallFunction_1279',
                                       'K2Node_VariableGet_921', 'K2Node_VariableSet_0', 'K2Node_CallFunction_0',
                                       'K2Node_CallArrayFunction_0', 'K2Node_CallArrayFunction_1')]
    positions = [item.get_node_pos() for item in obsolete]
    editor.remove_nodes(obsolete)

    variable_type = BLUEPRINTS.get_object_reference_type(door_class)
    assert editor.remove_member_variable('EntranceDoor')
    assert BLUEPRINTS.add_member_variable(puzzle, 'NativeEntranceDoor', variable_type)
    BLUEPRINTS.set_blueprint_variable_instance_editable(puzzle, 'NativeEntranceDoor', True)

    def native_call(name, position, owner=path):
        result = editor.add_call_function_node(f'{owner}:{name}')
        assert result, name
        BLUEPRINTS.set_node_pos(result, position)
        return result

    find_door = native_call(finder, positions[5], finder_path)
    is_valid = native_call('IsValid', positions[6], '/Script/Engine.KismetSystemLibrary')
    set_door = editor.add_set_member_variable_node('NativeEntranceDoor')
    get_door = editor.add_get_member_variable_node('NativeEntranceDoor')
    BLUEPRINTS.set_node_pos(set_door, positions[4])
    BLUEPRINTS.set_node_pos(get_door, positions[3])

    selected = BLUEPRINTS.find_output_pin(find_door, finder_output)
    checked_wire(selected, BLUEPRINTS.find_input_pin(set_door, 'NativeEntranceDoor'))
    checked_wire(selected, BLUEPRINTS.find_input_pin(is_valid, 'Object'))
    checked_wire(BLUEPRINTS.find_output_pin(is_valid, 'ReturnValue'), BLUEPRINTS.find_input_pin(found_branch, 'Condition'))
    door = BLUEPRINTS.find_output_pin(get_door, 'NativeEntranceDoor')

    start_lock = native_call(lock_function, positions[0])
    bind_lock = native_call(lock_function, positions[1])
    unlock = native_call(unlock_function, positions[2])
    for input_actor, call in ((door, start_lock), (selected, bind_lock), (door, unlock)):
        checked_wire(input_actor, BLUEPRINTS.find_input_pin(call, 'self'))
    for call in (start_lock, bind_lock):
        checked_literal(call, lock_parameter, 'true')

    for before, after in ((find_start, found_branch), (found_branch, set_door),
                          (start_branch, start_lock), (start_lock, after_start_lock),
                          (set_door, bind_lock), (solved_flag, unlock), (unlock, after_unlock)):
        source = (BLUEPRINTS.find_output_pin(before, 'then') if before in (start_branch, found_branch)
                  else BLUEPRINTS.find_then_pin(before))
        checked_wire(source, BLUEPRINTS.find_execute_pin(after))

    BLUEPRINTS.compile_blueprint(puzzle)
    assert not editor.list_nodes_with_errors(), editor.list_nodes_with_errors()
    if save:
        assert ASSETS.save_loaded_asset(puzzle, False), PUZZLE_PATH
    ue.log('VRDoor migration: sewing puzzle graph compiled.')


def spawn_door(old, door_class):
    label = old.get_actor_label()
    new = ACTORS.spawn_actor_from_class(door_class, old.get_actor_location(), old.get_actor_rotation())
    assert new, label
    new.set_actor_scale3d(old.get_actor_scale3d())
    old_mesh, new_mesh = old.static_mesh_component, new.static_mesh_component
    new_mesh.set_static_mesh(old_mesh.static_mesh)
    for index in range(old_mesh.get_num_materials()):
        new_mesh.set_material(index, old_mesh.get_material(index))
    new_mesh.set_collision_profile_name(old_mesh.get_collision_profile_name())
    new_mesh.set_collision_enabled(old_mesh.get_collision_enabled())
    for name in dir(ue.CollisionChannel):
        if name.startswith('ECC_') and name != 'ECC_MAX':
            channel = getattr(ue.CollisionChannel, name)
            new_mesh.set_collision_response_to_channel(channel, old_mesh.get_collision_response_to_channel(channel))

    is_exit = old.actor_has_tag('Round1Exit')
    is_exit_blueprint = old.get_class().get_name() == 'BP_Round1Door_C'
    clockwise = is_exit if is_exit_blueprint else old.get_editor_property('SwingDirection') > 0
    new.set_editor_property('tags', old.tags)
    new.set_editor_property('DoorLocked', is_exit or old.get_editor_property('DoorLocked'))
    new.set_editor_property('bLowLockDoor', old.get_editor_property('LowLockDoor'))
    new.set_editor_property('bClockwise', clockwise)
    new.set_editor_property('MaxOpenAngle', 90.0 if is_exit else (104.0 if is_exit_blueprint else 105.0))
    if is_exit:
        new.set_editor_property('DestinationMap', MAP_ROOT + 'L_ROUND2')
    new.set_folder_path(old.get_folder_path())
    new.set_actor_label(label)
    return new


def migrate_map(name, door_class):
    actors = load_map(name)
    old_doors = legacy_doors(actors)
    assert len(old_doors) == MAPS[name], name
    new_doors = [spawn_door(old, door_class) for old in old_doors]

    if name == 'L_ROUND1':
        puzzle = next(actor for actor in actors if actor.get_class().get_name() == 'BP_SewingDesktopPreview_C')
        puzzle.set_editor_property('NativeEntranceDoor', find_exit(new_doors))

    notices = set()
    for old, new in zip(old_doors, new_doors):
        for child in old.get_attached_actors():
            if child.actor_has_tag('LockButtonFront') or child.actor_has_tag('LockButtonBack'):
                keep = ue.AttachmentRule.KEEP_WORLD
                assert child.attach_to_actor(new, '', keep, keep, keep, False), child.get_actor_label()
        for name in ('LockedNoticeFront', 'LockedNoticeBack'):
            notice = old.get_editor_property(name)
            if notice:
                notices.add(notice)
    assert ACTORS.destroy_actors(old_doors + list(notices))
    assert LEVELS.save_current_level(), name


def backup():
    paths = [f'Content/HorrorApartment/Maps/{name}.umap' for name in MAPS]
    paths.append(f'Content/{PUZZLE_PATH.removeprefix("/Game/")}.uasset')
    root = PROJECT / 'Saved' / 'DoorRebuild' / f'BeforeNativeMigration-{datetime.now():%Y%m%d-%H%M%S-%f}'
    for path in paths:
        destination = root / path
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(PROJECT / path, destination)
    return root, paths


def retire_legacy_blueprints(root, paths):
    remaining = {path: ASSETS.find_package_referencers_for_asset(path, True) for path in DOOR_BLUEPRINTS}
    if any(remaining.values()):
        ue.log_warning(f'Legacy door assets still have references and were kept: {remaining}')
        return
    for path in DOOR_BLUEPRINTS:
        local = f'Content/{path.removeprefix("/Game/")}.uasset'
        destination = root / local
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(PROJECT / local, destination)
        paths.append(local)
    for path in DOOR_BLUEPRINTS:
        assert ASSETS.delete_asset(path), path
        ue.log(f'VRDoor migration retired {path}.')


def main():
    mode = os.environ.get('DAMMY_VR_DOOR_MIGRATION', 'survey')
    assert mode in ('survey', 'check-puzzle', 'apply'), mode
    if mode == 'check-puzzle':
        # Compile the graph rewiring against two compatible native Actor signatures without saving.
        rewire_puzzle(ue.Actor.static_class(), '/Script/Engine.Actor',
                      '/Script/Engine.GameplayStatics', 'GetPlayerPawn', 'ReturnValue',
                      'SetActorHiddenInGame', 'bNewHidden', 'K2_DestroyActor', False)
        return

    counts = survey()
    if mode == 'survey' or all(count == 0 for count in counts.values()):
        return

    assert counts == MAPS, 'Finish or restore the previous migration before retrying.'
    door_class = ue.load_class(None, DOOR_CLASS_PATH)
    assert door_class, 'Build and enable the VRDoors plugin before applying the migration.'
    root, paths = backup()
    try:
        rewire_puzzle(door_class, DOOR_CLASS_PATH, DOOR_CLASS_PATH, 'FindRound1Exit', 'ReturnValue',
                      'SetStoryLocked', 'bLocked', 'UnlockDoor', True)
        for name in MAPS:
            migrate_map(name, door_class)
        assert not any(survey().values())
        retire_legacy_blueprints(root, paths)
    except Exception:
        # No disk changes survive a failed application. Run in a commandlet so it exits after a failure.
        gc.collect()
        for path in paths:
            shutil.copy2(root / path, PROJECT / path)
        raise


main()
