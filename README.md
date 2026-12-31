<a id="readme-top"></a>

<div align="center">

[![Contributors][contributors-shield]][contributors-url]
[![Forks][forks-shield]][forks-url]
[![Stargazers][stars-shield]][stars-url]
[![Issues][issues-shield]][issues-url]
[![LGPL-2.1][license-shield]][license-url]

<br />

<h3 align="center">gst-projectm</h3>

  <p align="center">
    GStreamer plugin utilizing the <a href="https://github.com/projectM-visualizer/projectm" target="_blank">ProjectM</a> library.
    <br />
    <br />
    <a href="https://github.com/projectM-visualizer/gst-projectm/issues" target="_blank">Report Bug</a>
    ·
    <a href="https://github.com/projectM-visualizer/gst-projectm/issues" target="_blank">Request Feature</a>
  </p>
</div>

<br />

<!-- TABLE OF CONTENTS -->
<details>
  <summary>Table of Contents</summary>
  <ol>
    <li><a href="#getting-started">Getting Started</a></li>
    <li>
      <a href="#easy-audio-to-video-conversion">Easy Audio to Video Conversion</a>
      <ul>
        <li><a href="#docker-container">Using Docker Container</a></li>
        <li><a href="#conversion-examples">Conversion Examples</a></li>
        <li><a href="#customizing-visualizations">Customizing Visualizations</a></li>
      </ul>
    </li>
    <li><a href="#manual-usage">Manual Usage</a></li>
    <li><a href="#contributing">Contributing</a></li>
    <li><a href="#license">License</a></li>
    <li><a href="#support">Support</a></li>
    <li><a href="#contact">Contact</a></li>
  </ol>
</details>

<br />

<!-- GETTING STARTED -->

## Getting Started

The plugin adds the `projectm` element to GStreamer. It turns audio into video of [projectM](https://github.com/projectM-visualizer/projectm) visualizations, in `gst-launch-1.0` and in every application that uses GStreamer.

There are several ways to get it:

| Option | What it does | Guide |
| --- | --- | --- |
| Install a package | Adds the plugin to the GStreamer that is installed. projectM is included. | [Linux](docs/LINUX.md#installing-a-package) · [macOS](docs/OSX.md#installing-a-package) · [Windows](docs/WINDOWS.md#installing-a-package) |
| AppImage or Flatpak | Runs pipelines like `gst-launch-1.0` does, without installing GStreamer or the plugin. | [Linux](docs/LINUX.md#appimage-and-flatpak) |
| Build from source | For development, another projectM, or OpenGL ES. | [Linux](docs/LINUX.md#building-on-linux) · [macOS](docs/OSX.md#building-on-osx) · [Windows](docs/WINDOWS.md#building-on-windows) |
| Docker container | Converts an audio file to a video with one command. | [Easy Audio to Video Conversion](#easy-audio-to-video-conversion) |

The packages are on the [releases](https://github.com/projectM-visualizer/gst-projectm/releases) page:

| Package | For |
| --- | --- |
| `.deb` | Ubuntu 24.04 and 26.04 |
| `.rpm` | Fedora 44 and 45 |
| AppImage, Flatpak | Linux, x86_64 |
| `.tar.gz` | macOS 11 or newer |
| `.zip` | Windows, x64 |

Presets and textures are not included. Get them separately and pass the directories to the element:

```shell
git clone https://github.com/projectM-visualizer/presets-cream-of-the-crop.git ~/projectM-presets
git clone https://github.com/projectM-visualizer/presets-milkdrop-texture-pack.git ~/projectM-textures

gst-launch-1.0 audiotestsrc ! audioconvert ! \
  projectm preset="$HOME/projectM-presets" texture-dir="$HOME/projectM-textures" preset-duration=10 ! \
  videoconvert ! autovideosink
```

Once the plugin has been installed, you can use it something like this:

```shell
gst-launch pipewiresrc ! queue ! audioconvert ! projectm preset=/usr/local/share/projectM/presets preset-duration=5 ! video/x-raw,width=2048,height=1440,framerate=60/1 ! videoconvert ! xvimagesink sync=false
```

Or to convert an audio file to video:

```shell
filesrc location=input.mp3 ! decodebin name=dec \
    decodebin ! tee name=t \
      t. ! queue ! audioconvert ! audioresample ! \
            capsfilter caps="audio/x-raw, format=F32LE, channels=2, rate=44100" ! avenc_aac bitrate=256000 ! queue ! mux. \
      t. ! queue ! audioconvert ! projectm preset=/usr/local/share/projectM/presets preset-duration=3 mesh-size=1024,576 ! \
            identity sync=false ! videoconvert ! videorate ! video/x-raw,framerate=60/1,width=3840,height=2160 ! \
            x264enc bitrate=35000 key-int-max=300 speed-preset=veryslow ! video/x-h264,stream-format=avc,alignment=au ! queue ! mux. \
  mp4mux name=mux ! filesink location=render.mp4;
```

Available options

```shell
gst-inspect projectm
```

<p align="right">(<a href="#readme-top">back to top</a>)</p>

## [Demo Videos (4K)](https://www.youtube.com/watch?v=fI3BMiVDQgU&list=PLFLkbObX4o6TK1jGL6pm1wMwvq2FXnpYJ&index=7)

https://www.youtube.com/watch?v=fI3BMiVDQgU&list=PLFLkbObX4o6TK1jGL6pm1wMwvq2FXnpYJ&index=7

<!-- EASY AUDIO TO VIDEO CONVERSION -->

## Easy Audio to Video Conversion

We provide a simple way to convert audio files to video with ProjectM visualizations using Docker. This method requires no manual installation of dependencies, as everything is packaged in a Docker container.

### Docker Container

The included Docker container has:

- ProjectM library and presets
- GStreamer with all necessary plugins
- The gst-projectm plugin compiled and ready to use
- GPU acceleration support (NVIDIA, AMD, or Intel)

#### Prerequisites

- [Docker](https://docs.docker.com/get-docker/) installed on your system
- For GPU acceleration:
  - NVIDIA GPUs: [NVIDIA Container Toolkit](https://docs.nvidia.com/datacenter/cloud-native/container-toolkit/install-guide.html)
  - AMD/Intel GPUs: No additional installation required

#### Quick Start

1. Clone this repository:

   ```bash
   git clone https://github.com/projectM-visualizer/gst-projectm.git
   cd gst-projectm
   ```

2. Convert an audio file to video:
   ```bash
   ./projectm-convert -i your-audio-file.mp3 -o output-video.mp4
   ```

The first run will build the Docker container automatically. It will take a good while, so be patient. Once built, it will be cached for future runs.

Note that running the conversion can take hours depending on the length of the audio file and the selected settings.

### Conversion Examples

#### Basic Conversion

Convert an MP3 to a 1080p MP4 with default settings:

```bash
./projectm-convert -i my-song.mp3 -o my-visualization.mp4
```

#### 4K Resolution

Create a 4K video with higher bitrate:

```bash
./projectm-convert -i my-song.mp3 -o my-visualization-4k.mp4 --video-size 3840x2160 -b 16000
```

#### High Quality Render

For creating high quality videos (slower encoding):

```bash
./projectm-convert -i my-song.mp3 -o my-visualization-hq.mp4 --speed veryslow --mesh 2048x1152
```

#### Quick Test Run

For quick testing (lower quality but faster encoding):

```bash
./projectm-convert -i my-song.mp3 -o my-visualization-test.mp4 --speed ultrafast --video-size 1280x720
```

### Customizing Visualizations

The conversion script supports customizing various aspects of the visualization:

| Option                | Description                                        | Default         |
| --------------------- | -------------------------------------------------- | --------------- |
| `-d, --duration SEC`  | Time in seconds between preset transitions         | 6               |
| `--mesh WxH`          | Mesh size for visualization calculations           | 1024x576        |
| `--video-size WxH`    | Output video resolution                            | 1920x1080       |
| `-r, --framerate FPS` | Output video frame rate                            | 60              |
| `-b, --bitrate KBPS`  | Output video bitrate in kbps                       | 8000            |
| `--speed PRESET`      | x264 encoding speed preset (ultrafast to veryslow) | medium          |
| `-p, --preset DIR`    | Path to custom presets directory                   | Default presets |

#### Using Custom Presets

If you have your own ProjectM preset files:

```bash
./projectm-convert -i my-song.mp3 -o my-visualization.mp4 -p /path/to/your/presets
```

<p align="right">(<a href="#readme-top">back to top</a>)</p>

<!-- MANUAL USAGE -->

## Manual Usage

Once the plugin has been installed, you can use it something like this:

```shell
gst-launch pipewiresrc ! queue ! audioconvert ! projectm preset=/usr/local/share/projectM/presets preset-duration=5 ! video/x-raw,width=2048,height=1440,framerate=60/1 ! videoconvert ! xvimagesink sync=false
```

Or to convert an audio file to video:

```shell
gst-launch-1.0 -e \
  filesrc location=input.mp3  ! \
    decodebin ! tee name=t \
      t. ! queue ! audioconvert ! audioresample ! \
            capsfilter caps="audio/x-raw, format=F32LE, channels=2, rate=44100" ! avenc_aac bitrate=320000 ! queue ! mux. \
      t. ! queue ! audioconvert ! projectm preset=/usr/local/share/projectM/presets texture-dir=/usr/local/share/projectM/textures preset-duration=6 mesh-size=1024,576 ! \
            identity sync=false ! videoconvert ! videorate ! video/x-raw,framerate=60/1,width=3840,height=2160 ! \
            x264enc bitrate=50000 key-int-max=200 speed-preset=veryslow ! video/x-h264,stream-format=avc,alignment=au ! queue ! mux. \
    mp4mux name=mux ! filesink location=output.mp4
```

You may need to adjust some elements which may or may not be present in your GStreamer installation, such as x264enc, avenc_aac, etc.

With an NVIDIA GPU, frames can go straight from OpenGL to the encoder, without a copy in system memory:

```shell
gst-launch-1.0 -e \
  filesrc location=input.mp3 ! decodebin ! audioconvert ! audioresample ! \
    projectm preset=/usr/local/share/projectM/presets preset-duration=6 ! \
    "video/x-raw(memory:GLMemory),format=NV12,width=3840,height=2160,framerate=60/1" ! \
    nvh264enc ! h264parse ! mp4mux ! filesink location=output.mp4
```

Use NV12 for `nvh264enc`. It encodes RGBA with the wrong colors.

Available options:

```shell
gst-inspect projectm
```

### Knowing which preset is playing

Each time the playlist switches to another preset, the element posts an element message named `projectm-preset-switched` on the bus:

| Field | Type | Description |
| --- | --- | --- |
| `preset` | string | Path of the preset file. Bytes that aren't UTF-8 are replaced, so use `index` to tell such presets apart. |
| `index` | uint | Its position in the playlist |
| `hard-cut` | boolean | `TRUE` if it replaced the last preset at once, without a transition |
| `timestamp` | uint64 | Timestamp of the frame that was rendered when the switch happened. The new preset is visible from the next frame on, blended in over `soft-cut-duration`. `GST_CLOCK_TIME_NONE` for the preset that is loaded at startup. |

```c
if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ELEMENT &&
    gst_message_has_name(msg, "projectm-preset-switched")) {
  const GstStructure *s = gst_message_get_structure(msg);
  g_print("Now playing %s\n", gst_structure_get_string(s, "preset"));
}
```

`gst-launch-1.0 -m` prints these messages. There are none with `enable-playlist=false`.

<p align="right">(<a href="#readme-top">back to top</a>)</p>

<!-- CONTRIBUTING -->

## Contributing

Contributions are what make the open source community such an amazing place to learn, inspire, and create. Any contributions you make are **greatly appreciated**.

If you have a suggestion that would make this better, please fork the repo and create a pull request. You can also simply open an issue with the tag "enhancement".
Don't forget to give the project a star! Thanks again!

1. Fork the Project
2. Create your Feature Branch (`git checkout -b feature/AmazingFeature`)
3. Commit your Changes (`git commit -m 'Add some AmazingFeature'`)
4. Push to the Branch (`git push origin feature/AmazingFeature`)
5. Open a Pull Request

Please run the [tests](docs/TESTING.md) and `clang-format` first, and add a test for bugs you fix.

<p align="right">(<a href="#readme-top">back to top</a>)</p>

<!-- LICENSE -->

## License

Distributed under the LGPL-2.1 license. See `LICENSE` for more information.

<p align="right">(<a href="#readme-top">back to top</a>)</p>

<!-- SUPPORT -->

## Support

[![Discord][discord-shield]][discord-url]

<p align="right">(<a href="#readme-top">back to top</a>)</p>

<!-- CONTACT -->

## Contact

Blaquewithaq (Discord: SoFloppy#1289) - [@anomievision](https://twitter.com/anomievision) - anomievision@gmail.com

Mischa (Discord: mish) - [@revmischa](https://github.com/revmischa)

<p align="right">(<a href="#readme-top">back to top</a>)</p>

<!----------------------------------------------------------------------->
<!-- MARKDOWN LINKS & IMAGES -->
<!-- https://www.markdownguide.org/basic-syntax/#reference-style-links -->

[contributors-shield]: https://img.shields.io/github/contributors/projectM-visualizer/gst-projectm.svg?style=for-the-badge
[contributors-url]: https://github.com/projectM-visualizer/gst-projectm/graphs/contributors
[forks-shield]: https://img.shields.io/github/forks/projectM-visualizer/gst-projectm.svg?style=for-the-badge
[forks-url]: https://github.com/projectM-visualizer/gst-projectm/network/members
[stars-shield]: https://img.shields.io/github/stars/projectM-visualizer/gst-projectm.svg?style=for-the-badge
[stars-url]: https://github.com/projectM-visualizer/gst-projectm/stargazers
[issues-shield]: https://img.shields.io/github/issues/projectM-visualizer/gst-projectm.svg?style=for-the-badge
[issues-url]: https://github.com/projectM-visualizer/gst-projectm/issues
[license-shield]: https://img.shields.io/github/license/projectM-visualizer/gst-projectm.svg?style=for-the-badge
[license-url]: https://github.com/projectM-visualizer/gst-projectm/blob/master/LICENSE
[crates-shield]: https://img.shields.io/crates/v/gst-projectm?style=for-the-badge
[crates-url]: https://crates.io/crates/gst-projectm
[crates-dl-shield]: https://img.shields.io/crates/d/gst-projectm?style=for-the-badge
[crates-dl-url]: https://crates.io/crates/gst-projectm
[discord-shield]: https://img.shields.io/discord/737206408482914387?style=for-the-badge
[discord-url]: https://discord.gg/7fQXN43n9W
