from pathlib import Path
import plistlib
import subprocess
import sys

app = Path(sys.argv[1])
info = plistlib.loads((app / 'Info.plist').read_bytes())
assert info['CFBundleIdentifier'] == 'com.boucydesigns.daytona'
assert info['CADisableMinimumFrameDurationOnPhone'] is True
assert info['UIFileSharingEnabled'] is True
assert info['CFBundleShortVersionString'] == '0.5'
assert str(info['CFBundleVersion']) == '18', 'Unexpected iOS bundle build number'
assert info.get('NSLocalNetworkUsageDescription')
assert info.get('CFBundleIcons')
binary = app / info['CFBundleExecutable']
archs = subprocess.check_output(['lipo', '-archs', str(binary)], text=True).strip()
assert archs == 'arm64', archs
strings = subprocess.check_output(['strings', str(binary)], text=True)
for marker in ('Show FPS counter', 'Output %.1f FPS', '3D motion interpolation (experimental)', 'daytona.motion.picture', 'daytona-motion.csv', 'buffer_dropped_total', 'blend_state,captured_objects,matched_objects,scene_check,seam_pinned,seam_conflict,native_geometry_fallback,checker_moved', 'daytona.pacing.minimum_duration', 'daytona.pacing.probe', 'DaytonaIOSRumbleContext',
               'Hardware VRR not verified', 'daytona-pacing.csv',
               'Sync to display (60 fps, +4.3% speed)',
               'VRR pacing (iOS native request, experimental)'):
    assert marker in strings, marker
for forbidden in ('VRR pacing (G-Sync / FreeSync)', 'Graphics API (Restart Required)',
                  'Legacy Logitech wheel support (Restart Required)'):
    assert forbidden not in strings, forbidden
print('IPA verified: arm64, bundle identity/version, ProMotion opt-in, telemetry, iOS options; no desktop-only controls')
