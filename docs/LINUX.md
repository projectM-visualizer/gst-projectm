## Installing a package

The [releases](https://github.com/projectM-visualizer/gst-projectm/releases) have packages for Ubuntu and Fedora. They include projectM.

```bash
sudo apt install ./gstreamer1.0-projectm-static-gl_*.deb # Ubuntu
sudo dnf install ./gstreamer1-projectm-static-gl-*.rpm # Fedora

gst-inspect-1.0 projectm
```

### AppImage and Flatpak

These run on other distributions as well, and don't need GStreamer to be installed. They don't add the plugin to an installed GStreamer either, but take the arguments of `gst-launch-1.0`:

```bash
chmod +x gst-projectm-*.AppImage
./gst-projectm-*.AppImage audiotestsrc ! audioconvert ! projectm ! videoconvert ! autovideosink

flatpak install --user ./gst-projectm-*.flatpak
flatpak run org.projectmvisualizer.GstLaunch audiotestsrc ! audioconvert ! projectm ! videoconvert ! autovideosink
```

Without arguments they show what the default audio input hears. Presets are not included. The Flatpak can only access files in your home directory.

They have no H.264 encoder that works on every computer, because x264 is under the GPL. This saves a video as WebM instead:

```bash
./gst-projectm-*.AppImage -e webmmux name=mux ! filesink location=video.webm \
  filesrc location=music.mp3 ! decodebin ! tee name=audio \
  audio. ! queue ! audioconvert ! audioresample ! projectm preset=/path/to/presets ! \
    video/x-raw,width=1280,height=720,framerate=30/1 ! videoconvert ! vp8enc deadline=1 target-bitrate=8000000 ! mux. \
  audio. ! queue max-size-time=0 max-size-bytes=0 max-size-buffers=0 ! audioconvert ! audioresample ! opusenc ! mux.
```

## Building on Linux

### Prerequisites

* [Git](https://git-scm.com/download/win)
* [Ninja](https://github.com/ninja-build/ninja)
* [CMake](https://cmake.org/download/) (3.8 or higher)
* [GStreamer](https://gstreamer.freedesktop.org/download/) (1.16 or higher)
* [ProjectM](https://github.com/projectM-visualizer/projectm) (4.2 or higher, or a build of its master branch)

### Building

1. Download (or clone, if git installed) the repository

```bash
git clone https://github.com/projectM-visualizer/gst-projectm.git
``` 

2. Setup

```bash
./setup.sh
# OR
./setup.sh --auto # Skips prompts by using default options
```

1. Set Environment Variables

- PROJECTM_ROOT - Path to built projectM directory
  - Defaults to "/usr/local" if ProjectM found

```bash
echo "export PROJECTM_ROOT=YOUR_PATH_HERE" >> ~/.bashrc
echo "" >> ~/.bashrc
source ~/.bashrc
# OR
echo "export PROJECTM_ROOT=YOUR_PATH_HERE" >> ~/.zshrc
echo "" >> ~/.zshrc
source ~/.zshrc
```

4. Run build script

```bash
.\build.sh

.\build.sh --auto # Skips prompts by using default options
```

If your projectM was built with `-DENABLE_GLES=ON`, the plugin has to use OpenGL ES as well. Otherwise it fails with "Subclass failed to initialize". The build script has no option for this, so run CMake yourself:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DPROJECTM_GLES=ON -DCMAKE_PREFIX_PATH="$PROJECTM_ROOT"
cmake --build build
```

Without `-DCMAKE_BUILD_TYPE=Release` the compiler doesn't optimize. With OpenGL ES the plugin reorders the bytes of each frame in system memory itself, which takes about 12 ms for a 4K frame then, instead of 2 ms.

On X11, also set `GST_GL_PLATFORM=egl` when using the plugin. GStreamer uses GLX there by default, and can't create OpenGL ES contexts with it.

### Installing

#### Automatic

The build script will ask if you want to install the plugin.

#### Manual

1. Create GStreamer plugins directory.

```bash
mkdir -p $HOME/.local/share/gstreamer-1.0/plugins/
```

2. Copy the built plugin to the plugins directory.

```bash
mv "dist/libgstprojectm.so" "$HOME/.local/share/gstreamer-1.0/plugins/libgstprojectm.so"
```

3. Set GST_PLUGIN_PATH environment variable to the plugins directory.

```bash
echo "export GST_PLUGIN_PATH=$HOME/.local/share/gstreamer-1.0/plugins/" >> ~/.bashrc
echo "" >> ~/.bashrc
source ~/.bashrc
# OR
echo "export GST_PLUGIN_PATH=$HOME/.local/share/gstreamer-1.0/plugins/" >> ~/.zshrc
echo "" >> ~/.zshrc
source ~/.zshrc
# OR
echo "export GST_PLUGIN_PATH=$HOME/.local/share/gstreamer-1.0/plugins/" >> ~/.zprofile
echo "" >> ~/.zprofile
source ~/.zprofile
# OR
echo "export GST_PLUGIN_PATH=$HOME/.local/share/gstreamer-1.0/plugins/" >> ~/.bash_profile
echo "" >> ~/.bash_profile
source ~/.bash_profile
```

### Using

To utilize the plugin with the example, please install GStreamer

```bash
gst-launch-1.0 audiotestsrc ! queue ! audioconvert ! projectm ! "video/x-raw,width=512,height=512,framerate=60/1" ! videoconvert ! xvimagesink sync=false
```

Messages from projectM, such as problems with a preset, and the presets it switches to are part of GStreamer's debug output:

```bash
GST_DEBUG=projectm:INFO gst-launch-1.0 ...
```

### Testing

```bash
./test.sh --inspect # Inspect the plugin
./test.sh --audio # Test the plugin with audio
./test.sh --preset # Test the plugin with a preset
./test.sh --properties # Test the plugin with properties
./test.sh --output-video # Test the plugin with video output (video only)
./test.sh --encode-output-video # Test the plugin with encoded video output (audio/video)
```