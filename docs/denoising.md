# Denoising final images

The **Denoised beauty** view applies Intel Open Image Denoise 2.5.1 to the finished, linear RGB adaptive film. The CPU RT filter runs at high quality, using color alone. The filtered film goes through the same exposure, ACES filmic fit and sRGB transfer as the raw image. OIDN can smooth thin highlights and caustic detail. Select **Raw beauty** to compare. Timing, error and routing measurements use the original unfiltered rendering. The gallery previews work offline.

## Use OIDN on a new render

1. Download the Intel Open Image Denoise binary release for your platform and extract the whole archive. Keep its libraries alongside `bin`. [Official 2.5.1 binaries](https://github.com/RenderKit/oidn/releases/tag/v2.5.1)
2. Add the extracted `bin` to `PATH`, set `OIDN_DENOISE` to the complete `oidnDenoise` executable path, or put the unpacked `bin` and library directories inside `tools/oidn/`. Restart the viewer and select **Denoise final image** in the Render panel.
3. The run folder contains `image.pfm`, its raw PNG, and separate `image_denoised.pfm` and `image_denoised.png` files. The raw PFM is the input for the experiment.

To process an existing linear RGB film directly on Windows, run this from the project's folder. On macOS or Linux use `python3`, with the path to your own `oidnDenoise` executable.

```powershell
py -3 tools/denoise.py renders/example/image.pfm --exe "C:\Tools\oidn\bin\oidnDenoise.exe" --out renders/example/filtered
```

The `--exposure` setting controls only the output PNG. Its default is 0 EV. Match the raw renderer's `--exposure` for an equal display comparison. `--threads` controls CPU parallelism. Downloading OIDN is optional when using the renderer and viewing the included images. Intel distributes the software under Apache License 2.0. [Official documentation](https://www.openimagedenoise.org/documentation.html) · [Project and license](https://github.com/RenderKit/oidn)
