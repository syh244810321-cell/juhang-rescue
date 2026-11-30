// Degrees in the UI; prevent the controlled orbit from looking up through terrain.
export function orbitAngles(heading, pitch) {
  if (!Number.isFinite(heading) || !Number.isFinite(pitch)) throw new Error('无效视角')
  return { heading: ((heading % 360) + 360) % 360, pitch: Math.max(-90, Math.min(-5, pitch)) }
}

export function configureTerrainCamera(controller, C, reducedMotion = false) {
  controller.enableRotate = controller.enableTranslate = controller.enableTilt = controller.enableLook = controller.enableZoom = true
  // Right-drag is an orbit, not a competing drag-to-zoom gesture.
  controller.zoomEventTypes = [C.CameraEventType.WHEEL, C.CameraEventType.PINCH]
  controller.tiltEventTypes = [C.CameraEventType.RIGHT_DRAG, C.CameraEventType.MIDDLE_DRAG, C.CameraEventType.PINCH, { eventType: C.CameraEventType.LEFT_DRAG, modifier: C.KeyboardEventModifier.CTRL }]
  controller.lookEventTypes = { eventType: C.CameraEventType.LEFT_DRAG, modifier: C.KeyboardEventModifier.SHIFT }
  controller.enableCollisionDetection = true
  controller.maximumTiltAngle = Math.PI / 2
  controller.inertiaSpin = reducedMotion ? 0 : .6
  controller.inertiaZoom = reducedMotion ? 0 : .6
  controller.minimumZoomDistance = 120
}
