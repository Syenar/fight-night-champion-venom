# Build-TrueStereoScrape.py <decoded stock fnbgame.scrape> <output fnbgame.scrape>
#
# Venom true stereo (3D MODE = TRUE STEREO): writes a version of the game's in-fight frame script that
# draws each eye as a whole, normal 1280x720 frame (shadows, SSAO, scene, motion blur, post effects),
# then squeezes the two frames side by side and draws the HUD once per half. The input is the player's
# own fnbgame.scrape, decoded by fnc_content.exe unlzx from their game files; this script holds no game
# text beyond short anchors and only moves, repeats or wraps the stock lines.
#
# Each eye's pass is the stock pass, so every effect sees the full screen it was written for. The GPU
# plugin (venom_true_stereo) learns which eye is being drawn from tiny marker draws on a 16x16 surface:
#   viewport 2x2 = left eye, 4x2 = right eye, 6x2 = no eye (mono), 8x2 / 10x2 = placing the left /
#   right eye frame in its half (the next quad only; the marker scratch overlaps the frame's top-left
#   corner, so the left eye is placed last).
# Inside an eye it gives every 3D draw that eye's parallax; full-screen passes (w = 1) stay put. The
# shadow map is drawn before the eye marker, the post effects after the mono marker. When an eye frame
# is placed, the GPU crops a sliver of its outer edge, which sets the screen depth (no empty strip
# opens between the eyes).
#
# Exit 0 and the output file on success; any anchor that is missing or not unique stops the build.
import hashlib
import sys

STOCK_SHA256 = '2d1c956b63b78e7661fde819156a4e1edcea7e157f187aa13704bd1a40912c2f'
OUTPUT_SHA256 = 'cf6990c1f36f9867426354e53e68581bc45694c188ab681f80e749f3fd37dc2b'


def fail(msg):
    sys.stderr.write('Build-TrueStereoScrape: ' + msg + '\n')
    sys.exit(1)


def one(text, anchor):
    n = text.count(anchor)
    if n != 1:
        fail('anchor found %d times: %r' % (n, anchor[:60]))
    return text.index(anchor)


def replace_once(text, anchor, new):
    one(text, anchor)
    return text.replace(anchor, new)


MARKS = {'Left': '2 2', 'Right': '4 2', 'Mono': '6 2', 'PlaceLeft': '8 2', 'PlaceRight': '10 2'}


def build(t):
    # 1. Debug-green clear of the MSAA target -> black (edge strips of a shifted eye stay dark).
    t = replace_once(t, '\t\t\tsetclearcolor\t\t0 1 0 0\n', '\t\t\tsetclearcolor\t\t0 0 0 0\n')
    # No camera motion blur: it rebuilds each pixel's motion from the depth buffer with the centre
    # camera, so each eye's own offset reads as motion and near objects (ropes) smear over the
    # boxers. The boxer blur (real per-vertex motion) stays.
    # Venom true stereo: no boxer motion blur either (its blurred boxer copy does not line up with
    # each eye and shows as a faint outline around the characters).
    t = replace_once(t, '\tsettexture\t\tpostfx diffuseBoxerBlur \tVelocity_VelocityAndBlurBoxerTexture\t\n',
                     '\tsettexture\t\tpostfx diffuseBoxerBlur \tFrameBufferTexture\n')
    t = replace_once(t, '\tsettexture\t\tpostfx diffuseEnvBlur \t\tVelocity_BlurEnvTexture\n',
                     '\t// Venom true stereo: no camera motion blur (the centre camera reads the eye offset as motion)\n'
                     '\tsettexture\t\tpostfx diffuseEnvBlur \t\tFrameBufferTexture\n')

    # 2. Cut RenderFrame into: head (scope updates), body (shadow .. velocity), cleanUp, post, tail.
    rs = one(t, 'proc RenderFrame\n')
    re_ = t.index('endproc\n', rs) + len('endproc\n')
    proc = t[rs:re_]
    b_s = one(proc, '\tif shadow gPerObjectShadowsEnabled\n')
    clean = '\trenderbin\t\tcleanUp\n'
    c_s = one(proc, clean)
    post = ('\t// Switch to the main framebuffer\n\tsettarget\t\t0 FrameBuffer\n\tsetdepth\t\tDepthBuffer\n'
            '\n\t// Render the PostFX\n\tcallproc\t\tRenderPostFX\n')
    p_s = one(proc, post)
    if not (b_s < c_s < p_s):
        fail('RenderFrame order changed')
    head = proc[len('proc RenderFrame\n'):b_s]
    body = proc[b_s:c_s]
    tail = proc[p_s + len(post):-len('endproc\n')]
    if proc[c_s + len(clean):p_s].strip():
        fail('unexpected lines between cleanUp and the post effects')

    # Eye marker after the stock shadow map (normal path), so the shadow map is the same for both eyes.
    shadow = '\telse\n\t\t// Pre-render the shadow buffer\n\t\tcallproc\t\tGenerateShadowBuffer\n'
    one(body, shadow)
    ui = '\trenderbin\t\trenderui\n'
    one(tail, ui)

    # The character shadow map is drawn once, before the left eye, and kept in its own texture: its
    # stock texture is shared with the motion-blur velocity buffer (overwritten after the left eye),
    # and drawing the shadow objects a second time in the same frame leaves the right eye unshadowed.
    keep = ('\t\t// Venom true stereo: keep the shadow map for the right eye\n'
            '\t\tresolve\t\t\tVenomShadowKeep color0\n')
    reuse = ('\telse\n'
             '\t\t// Venom true stereo: the shadow map drawn for the left eye\n'
             '\t\tsettexture\t\tstatic shadowTexture VenomShadowKeepDepth\n'
             '\t\tsettexture\t\tstatic flatShadowTexture VenomShadowKeep\n')

    def eye(name):
        first = name == 'Left'
        # The eye marker goes after the SSAO pass: the SSAO / screen-space shadow texture is looked up
        # by the characters at their unshifted screen position, so it must be drawn unshifted too
        # (drawn per eye it put each eye's shading off by the eye shift: an outline at the edges and
        # flat, washed-out boxers in the right eye).
        ssao_end = '\t\tcallproc\t\tGenerateSSAORestoreDepth\n\tendif\n'
        b = body.replace(shadow, shadow + keep if first else reuse)
        if b.count(ssao_end) != 1:
            fail('SSAO block changed')
        b = b.replace(ssao_end, ssao_end + '\tcallproc\t\tVenomStereoMark_%s\n' % name)
        return ('\t// Venom true stereo: the whole %s-eye frame\n' % name.lower() + b +
                '\tcallproc\t\tVenomStereoMark_Mono\n')

    def place(x, tex):
        return ('\tsettarget\t\t0 FrameBuffer\n'
                '\tsetdepth\t\tNULL\n'
                '\tsetviewport\t\t%s 0 640 720\n'
                '\tsettexture\t\tstatic texture0 %s\n'
                '\tsetshader\t\tTransferShader\n'
                '\trenderquad\n') % (x, tex)

    new_proc = ('proc RenderFrame\n' + head + eye('Left') + post +
                '\t// Venom true stereo: keep the finished left-eye frame\n'
                '\tresolve\t\t\tVenomStereoLeftEye\n\n' +
                eye('Right') + clean + '\n' + post + '\n' +
                '\t// Venom true stereo: both eye frames side by side (each squeezed to 640x720)\n'
                '\tresolve\t\t\tFrameBufferTexture\n'
                '\tcallproc\t\tVenomStereoMark_PlaceRight\n' + place('640', 'FrameBufferTexture') +
                '\tcallproc\t\tVenomStereoMark_PlaceLeft\n' + place('0', 'VenomStereoLeftEye') +
                '\tsettarget\t\t0 FrameBuffer\n'
                '\tsetviewport\t\t0 0 FrameBuffer\n'
                '\tsetdepth\t\tDepthBuffer\n' +
                tail.replace(ui,
                             '\t// Venom true stereo: HUD once per eye half, at screen depth\n'
                             '\tsetviewport\t\t0 2 640 716\n' + ui +
                             '\tsetviewport\t\t640 2 640 716\n' + ui +
                             '\tsetviewport\t\t0 0 FrameBuffer\n') +
                'endproc\n')

    marks = ('\n// Venom true stereo: eye markers. The GPU plugin reads the marker viewport (2x2 left,\n'
             '// 4x2 right, 6x2 mono); the 16x16 surface is scratch.\n'
             'var\tsurface\t\t\tVenomStereoMarkRT\tedram\t16 16 format\n'
             'var\ttexture\t\t\tVenomStereoLeftEye\t$width0 $height0 format\n'
             'var\ttexture\t\t\tVenomShadowKeep\t\t512 512 A8R8G8B8\n'
             'var\ttexture\t\t\tVenomShadowKeepDepth\tfromtexture VenomShadowKeep depthformat 512 512\n\n')
    for name, vp in MARKS.items():
        marks += ('proc VenomStereoMark_%s\n'
                  '\tsettarget\t\t0 VenomStereoMarkRT\n'
                  '\tsetdepth\t\tNULL\n'
                  '\tsetviewport\t\t0 0 %s\n'
                  '\tsettexture\t\tstatic texture0 FrameBufferTexture\n'
                  '\tsetshader\t\tTransferShader\n'
                  '\trenderquad\n'
                  'endproc\n\n') % (name, vp)
    return t[:rs] + marks + new_proc + t[re_:]


def main():
    if len(sys.argv) != 3:
        fail('usage: Build-TrueStereoScrape.py <decoded stock fnbgame.scrape> <output>')
    raw = open(sys.argv[1], 'rb').read()
    if STOCK_SHA256 and hashlib.sha256(raw).hexdigest() != STOCK_SHA256:
        fail('the decoded fnbgame.scrape is not the expected TU2 file')
    text = raw.decode('latin-1').replace('\r\n', '\n')
    out = build(text).encode('latin-1')
    if OUTPUT_SHA256 and hashlib.sha256(out).hexdigest() != OUTPUT_SHA256:
        fail('the generated script differs from the verified build')
    with open(sys.argv[2], 'wb') as f:
        f.write(out)
    print(hashlib.sha256(out).hexdigest(), sys.argv[2])


if __name__ == '__main__':
    main()
