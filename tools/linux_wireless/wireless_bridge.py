# SPDX-License-Identifier: GPL-3.0-only
"""The touch bridge over Wi-Fi, with the screen and sound delivered on Linux.

Runs tools/bridge/usb_touch_bridge.py unchanged, apart from replacing the parts
of its screen mirroring that exist only on Windows:

* decoded media goes to the app over Unix sockets, which the app listens on in
  the directory named by IPHONEMIRROR_MEDIA_DIR (video.sock and audio.sock);
* the decoder is the program named by IPHONEMIRROR_DECODER;
* a second stream is opened for the device's sound;
* a screen that holds still does not end the mirroring.

Without --udid, the only saved wireless pairing is used.
"""
from __future__ import annotations

import asyncio
import contextlib
import json
import logging
import os
from pathlib import Path
import socket
import sys
import uuid

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'bridge'))

import usb_touch_bridge as bridge  # noqa: E402
import coredevice_media as media  # noqa: E402
import device_hub  # noqa: E402
from pymobiledevice3.pair_records import (  # noqa: E402
    get_remote_pairing_record_filename, iter_remote_paired_identifiers)
from pymobiledevice3.common import get_home_folder  # noqa: E402

log = logging.getLogger('iphoneMirror.wireless')
SOCKETS = ('video.sock', 'audio.sock')


def decoder_path() -> Path:
    path = Path(os.environ.get('IPHONEMIRROR_DECODER', ''))
    if not path.is_file():
        raise FileNotFoundError('The wireless decoder is missing; run scripts/linux/setup-wireless.sh')
    return path


class LinuxPipeline(media.MediaPipeline):
    """Feeds the decoders, whose output goes straight into the app's sockets."""

    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        # Makes the packet header carry the interface orientation.
        self.direct_video = True
        self.live_video = None

    async def _start_decoder(self, executable, channel):
        # Each decoder gets its own connection, so a replacement never
        # continues a frame its predecessor left unfinished.
        output = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            output.connect(str(Path(os.environ['IPHONEMIRROR_MEDIA_DIR']) / SOCKETS[channel]))
            return await asyncio.create_subprocess_exec(
                str(executable), *(['--audio'] if channel else []),
                stdin=asyncio.subprocess.PIPE, stdout=output.fileno(),
                stderr=asyncio.subprocess.DEVNULL)
        finally:
            output.close()

    async def start(self, audio=False):
        executable = decoder_path()
        try:
            for channel in range(2):
                process = await self._start_decoder(executable, channel)
                self.processes.append(process)
                output = asyncio.create_task(self._output(process, channel))
                self.output_tasks.append(output)
                tasks = [asyncio.create_task(self._input(channel, process)), output]
                self.decoder_tasks[channel] = tasks
                self.tasks.extend(tasks)
            self.feedback_task = asyncio.create_task(self._feedback())
            self.tasks.append(self.feedback_task)
        except BaseException:
            await self.close()
            raise

    async def _output(self, process, channel=0):
        status = await process.wait()
        if not self.closing and not self.finishing:
            log.warning('Wireless decoder %d ended with status %s', channel, status)
            self._decoder_failed(channel, 'decoder_exited')

    def _enqueue(self, unit, channel):
        super()._enqueue(unit, channel)
        # The pictures never come back here; admitted ones are what is counted.
        if channel:
            self.audio_frames += 1
        else:
            self.frames += 1
            self.decoded_video += 1

    async def mark_reconnecting(self):
        pass


def panel_size(info: dict, display_id: int):
    """The display's size in pixels, shorter side first, or None."""
    for display in info.get('displays') or []:
        if not isinstance(display, dict) or display.get('displayId') != display_id:
            continue
        mode = display.get('currentMode')
        for size in (mode.get('size') if isinstance(mode, dict) else None, display.get('nativeSize')):
            # The device reports these as floating-point numbers.
            if (isinstance(size, (list, tuple)) and len(size) == 2 and
                    all(isinstance(value, (int, float)) and 2 <= value <= 8192 for value in size)):
                short, long = sorted(int(value) for value in size)
                return short, long
    return None


class Sound:
    """The device's system audio, a stream of its own for one connection.

    The device cannot stop one stream of two, so this one stays open while the
    connection lasts and is ended with the screen stream control depends on.
    """

    def __init__(self, rsd):
        self.rsd = rsd
        self.session = uuid.uuid4()
        self.pipeline = None
        self.receiver = self.reader = self.answer = None

    async def start(self):
        service = device_hub.DisplayService(self.rsd)
        await asyncio.wait_for(service.connect(), 6)
        try:
            self.receiver = bridge.TunnelMediaReceiver(self.rsd._bridge_tunnel_address)
            own_sessions.add(self.session)
            self.answer = await asyncio.wait_for(service.start_audio_stream(
                receiver_ip=self.receiver.local_ip, receiver_port=self.receiver.port,
                sender_ip=self.rsd.service.address[0], client_session_id=self.session,
                timeout=7), 9)
        finally:
            with contextlib.suppress(Exception):
                await asyncio.wait_for(service.close(), .5)
        self.reader = asyncio.create_task(self._receive())

    def attach(self, pipeline):
        pipeline.configure_feedback(1, self.receiver, self.answer, self.rsd.service.address[0])
        self.pipeline = pipeline

    async def _receive(self):
        # The socket closes with its connection, which ends this task.
        with contextlib.suppress(OSError):
            while data := await self.receiver.recv():
                if self.pipeline is not None:
                    self.pipeline.feed(data, 1)


own_sessions: set = set()
_is_own_session = device_hub._is_own_media_session


def is_own_session(session, session_id):
    """Lets the screen stream be stopped while the sound stream is running."""
    return any(_is_own_session(session, known) for known in (session_id, *own_sessions))


_start_mirror = device_hub.CoreDeviceMirror.start
_close_mirror = device_hub.CoreDeviceMirror._close


async def start_mirror(mirror):
    try:
        size = panel_size(await bridge._read_touch_displays(mirror.rsd), mirror.display_id)
    except Exception as error:
        log.warning('Display size unavailable: %s', type(error).__name__)
        size = None
    if size:
        pipeline = mirror.pipeline
        pipeline.panel_width, pipeline.panel_height = size
        # The picture handed to the app needs even sides.
        pipeline.width, pipeline.height = (side + (side & 1) for side in size)
    log.info('Wireless mirroring starts, panel=%s', size)
    await _start_mirror(mirror)
    try:
        sound = getattr(mirror.rsd, '_linux_sound', None)
        if sound is None or sound.reader.done():
            sound = Sound(mirror.rsd)
            await sound.start()
            mirror.rsd._linux_sound = sound
            log.info('Wireless sound started')
        sound.attach(mirror.pipeline)
    except Exception as error:
        # The picture is worth keeping without sound.
        log.warning('Wireless sound unavailable: %s', type(error).__name__)


async def close_mirror(mirror):
    if sound := getattr(mirror.rsd, '_linux_sound', None):
        sound.pipeline = None
    await _close_mirror(mirror)


async def watch_mirror(hub, mirror):
    """Ends the mirroring only when it is broken, and says so."""
    while hub.mirror is mirror:
        await asyncio.sleep(1)
        if mirror.pipeline.pipe_failed or (mirror.reader and mirror.reader.done()):
            async with hub.lock:
                if hub.mirror is mirror:
                    await hub._stop_mirror()
                    await hub.owner.ipc.emit({'event': 'status', 'code': 'wireless_mirror_ended'})
            return


media.decoder_path = decoder_path
device_hub.MediaPipeline = LinuxPipeline
device_hub.CoreDeviceMirror.start = start_mirror
device_hub.CoreDeviceMirror._close = close_mirror
device_hub.DeviceHub._watch_mirror = watch_mirror
device_hub._is_own_media_session = is_own_session


def saved_device() -> str | None:
    """The device paired for wireless use; the newest record if there are more."""
    def age(identifier):
        try:
            return (get_home_folder() / get_remote_pairing_record_filename(identifier)).with_suffix(
                '.plist').stat().st_mtime
        except OSError:
            return 0
    identifiers = list(iter_remote_paired_identifiers())
    return max(identifiers, key=age) if identifiers else None


def main() -> int:
    if '--udid' not in sys.argv:
        identifier = saved_device()
        if identifier is None:
            print(json.dumps({'event': 'user_action_required', 'code': 'wireless_pairing_required'}),
                  flush=True)
            return 1
        sys.argv += ['--udid', identifier]
    if '--wireless' not in sys.argv:
        sys.argv.append('--wireless')
    return bridge.main()


if __name__ == '__main__':
    raise SystemExit(main())
