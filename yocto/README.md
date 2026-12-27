# For an image

A layer: `bitbake-layers add-layer yocto`. It needs meta-ivx (`ivx-service-users`: the user `ivx-android-auto`, the group `ivx-projection`)
and meta-openembedded's meta-oe.

| recipe | what |
|---|---|
| `ivx-android-auto-engine` | makes `openautocore`: OpenAutoCore at `engine/PIN`, made ours by `engine/apply.sh`. In no image |
| `ivx-android-auto-bridge` | makes `ivx-prj-bridge`. In no image |
| `ivx-plugin-android-auto` | the plugin, for the marketplace: its process, its view and the two programs above, in `/usr/libexec/ivx/android-auto` |
| `ivx-android-auto-system` | what only a bundle brings: the three units, the USB rule, the credential's rights, the entry in `/etc/ivx/services.d` |

The first two are GPL-3.0 and run as programs of their own. The build ends when a private key or a certificate is in the engine's sources
or in either program.

The image says which commit: `SRCREV_own`, and `SRCREV_hmi`, its own commit of ivx-hmi.

| setting | default | for |
|---|---|---|
| `IVX_AA_DECODER`, `IVX_AA_CONVERT` | `avdec_h264`; to NV12 | the board's decoder of H.264. Its package is the board's to bring |
| `IVX_AA_PHONE_MAKERS` | `18d1\|04e8` | makers whose phones are taken by the vendor's own interface alone (USB `ff/ff/00`) |

On the unit, the configuration package's `/etc/ivx/target.d/android-auto.env`, and over it `/etc/ivx/android-auto.env` by hand, say over `IVX_AA_DECODER`, `IVX_AA_CONVERT`, `IVX_AA_VIDEO` and `IVX_AA_MARGINS`.

The head unit's credential is in no package: `/security-zone/android-auto/cert.pem` and `key.pem`, brought by the car's owner. The engine
alone reads them; the bridge and the plugin's process have the same user, and their units keep the folder and the engine's process from them.
