"""What hangs on a Tekken 7 costume by bones of its own: the physics asset of a skeletal mesh (PA_CH_..).

Besides the cloth (apex.py) Tekken 7 moves pendants, cords, belt ends and tassels as Unreal's rigid bodies: the mesh's
physics asset has a body for such a bone (a SkeletalBodySetup: PhysicsType PhysType_Kinematic goes with the animation,
any other falls; DefaultInstance bEnableGravity) and a joint to the body it hangs on (a PhysicsConstraintTemplate). A
joint points its child's PriAxis1 (default its X axis) along its parent's PriAxis2 and lets it swing about that:
Swing1LimitDegrees about the third axis of the joint's frame, Swing2LimitDegrees about the second, each limited, locked
or free. Where the mesh is modelled need not be where it points: Leroy's medallion is modelled straight out before him
and falls.

Written for this project from the files themselves (no third-party code).
"""
import numpy as np

from .uasset import load, read_object

FREE = np.pi                        # a swing without a limit


def _asset(mesh):
    """The path of the physics asset a skeletal mesh's package imports, or None."""
    for i, im in enumerate(mesh.imports):
        if im.class_name == 'PhysicsAsset':
            return mesh.object_path(-1 - i).split('.')[0]
    return None


def _axes(at, side):
    """A joint's frame in one of its bones ((3, 3), its axes in the columns), in the axes the model has here: Unreal's
    y and z changed over (model._SWAP). at: the joint's instance; side: '1' the child's, '2' the parent's."""
    def axis(name, default):
        v = at.get(name + side)
        v = np.array(default if v is None else [v[n] for n in 'XYZ'] if isinstance(v, dict) else v, np.float64)
        return v[[0, 2, 1]] / max(np.linalg.norm(v), 1e-9)
    first, second = axis('PriAxis', (1.0, 0.0, 0.0)), axis('SecAxis', (0.0, 1.0, 0.0))
    return np.stack([first, second, np.cross(first, second)], 1)


def _swing(cone, number):
    """A swing's limit (rad)."""
    motion = str(cone.get('Swing%sMotion' % number, ''))
    if motion.endswith('Locked'):
        return 0.0
    return float(np.radians(cone.get('Swing%sLimitDegrees' % number, 45.0))) if motion.endswith('Limited') else FREE


def hanging(paks, path):
    """The bones of the skeletal mesh at `path` that fall: {bone name: {'parent': the bone its joint is on, 'child',
    'frame': the joint's axes in the bone's and in the parent's axes ((3, 3), in columns), 'swing': how far (rad) it
    swings about their second and third}}; {} for a mesh without a physics asset."""
    mesh = load(paks, path)
    asset = _asset(mesh)
    if asset is None or paks.find(asset) is None:
        return {}
    package = load(paks, asset)
    falls, joints = set(), {}
    for export in package.exports:
        if export.class_name == 'SkeletalBodySetup':
            body = read_object(package, export)[0]
            if body.get('PhysicsType') != 'PhysType_Kinematic' and body.get('DefaultInstance', {}).get(
                    'bEnableGravity', True):
                falls.add(str(body.get('BoneName')))
        elif export.class_name == 'PhysicsConstraintTemplate':
            at = read_object(package, export)[0].get('DefaultInstance', {})
            cone = at.get('ProfileInstance', {}).get('ConeLimit', {})
            joints[str(at.get('ConstraintBone1'))] = dict(
                parent=str(at.get('ConstraintBone2')), child=_axes(at, '1'), frame=_axes(at, '2'),
                swing=(_swing(cone, 2), _swing(cone, 1)))
    return {name: joints[name] for name in falls if name in joints}
