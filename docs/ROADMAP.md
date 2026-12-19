# Upgrade plan

This file only records plans. It does not mean the current version implements
them, and it is not a feature commitment for the current version.

## 1. Stability and compatibility

- Build a clean-environment test matrix across Windows 10/11, Apple Devices,
  iOS versions and USB chipsets.
- Add automated regression tests for disconnects, screen lock, unplugging,
  quick reconnects and several devices stopping at once.
- Add tests for failed-install rollback, permission errors and recovery after a
  restart to driver installation, repair and removal.

## 2. Wireless AirPlay

- Add monitoring of network bandwidth, packet loss, the decode queue and the
  actual frame rate.
- Offer optional adaptive quality suggestions based on network conditions,
  without changing a broadcast format the user already confirmed.
- Complete the handshake model mapping for iPhone, iPad and different system
  versions, and keep a maintainable local mapping table for unknown
  ProductType values.
- Evaluate discovery and connection strategies for IPv6, enterprise Wi-Fi
  client isolation and machines with several network adapters.

## 3. Wired mirroring and picture quality

- Keep verifying the picture output of modes A/B/C and the behaviour of video
  apps on new iOS versions.
- Provide safe presets, a reset to defaults and automatic fallback after a
  failure for advanced USB sizes.
- Add layered diagnostics of render frame rate, decode frame rate and source
  device resolution, so a local rendering limit is not mistaken for a degraded
  source stream.

## 4. Capture and creator tools

- Widen the long-running audio/video sync and poor-network regression matrix
  for built-in recording and RTMP, SRT and WebRTC/WHIP output.
- Add screenshot formats and a burst screenshot policy, while still keeping the
  app's own UI out of screenshots.
- Improve the layout of detached multi-device previews, window position memory
  and OBS scene setup helpers.

## 5. Release engineering

- Add Windows Authenticode signing and release package integrity checks.
- Run native, app logic, driver manager and packaging tests in GitHub Actions.
- Produce a reproducible SBOM, third-party binary checksums and a release asset
  list.
- Add templates for upgrade and rollback notes that distinguish stable,
  preview and driver component versions.

## 6. User experience

- Complete accessibility names, keyboard navigation and high-DPI checks.
- Make every error, confirmation, permission and reconnect prompt suggest an
  action in the same way.
- The maintainer adds tutorial screenshots one by one; before any public
  release, every screenshot has UDIDs, serial numbers, notifications and
  personal information in logs removed.
