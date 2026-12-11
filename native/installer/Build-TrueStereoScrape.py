# Build-TrueStereoScrape.py <decoded stock fnbgame.scrape> <output fnbgame.scrape>
#
# Venom true stereo (3D MODE = TRUE STEREO): writes a version of the game's in-fight frame script that
# draws each eye into its own half of the 1280x720 frame (half side-by-side). The input is the player's
# own fnbgame.scrape, decoded by fnc_content.exe unlzx from their game files; this script holds no game
# text beyond short anchors and only moves, repeats or wraps the stock lines. The GPU plugin
# (venom_true_stereo) gives every draw whose viewport is one eye's half that eye's offset.
#
#   - background (crowd, venue): drawn once per half of the 640x360 background buffer;
#   - foreground: the opaque part (boxers, ring, ropes) per eye, then ONE full-width background blit
#     (each half of the screen samples its own eye's half of the background), then the rest per eye;
#     the no-fake-DOF path draws the whole scene per eye;
#   - the debug-green clear of the MSAA target becomes black (it showed at the eye edges);
#   - motion blur: velocity masks and boxer velocity per 256x512 half of the velocity target;
#   - SSAO: the geometry passes (bake, ground-plane AO) per 320x360 half of the SSAO buffer;
#   - HUD: once per eye at screen depth (640x716, so the GPU eye test leaves it unshifted).
#
# Exit 0 and the output file on success; any anchor that is missing or not unique stops the build.
import hashlib
import sys

STOCK_SHA256 = '2d1c956b63b78e7661fde819156a4e1edcea7e157f187aa13704bd1a40912c2f'
OUTPUT_SHA256 = 'fff222eb0561b80e1eb4a5bbf5ac044bf01f2bbc9fb4a8e5b3780d385c55a558'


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


def block(text, start, end_line, from_pos=0):
    """Text from `start` (inclusive) up to and including the first `end_line` after it."""
    s = text.index(start, from_pos)
    e = text.index(end_line, s) + len(end_line)
    return s, e


def per_eye(indent, viewports, body, restore):
    out = ''
    for vp in viewports:
        out += indent + 'setviewport\t\t' + vp + '\n' + body
    return out + indent + 'setviewport\t\t' + restore + '\n'


def build(t):
    T3 = '\t\t\t'
    # 1. Background per eye.
    call_bg = T3 + 'callproc\t\t\tRenderScene_Background\n'
    t = replace_once(t, call_bg,
                     T3 + '// Venom true stereo: background once per eye half\n' +
                     per_eye(T3, ['0 0 320 360', '320 0 320 360'], call_bg, '0 0 BackgroundFrameBuffer'))
    # 2. Debug-green clear of the MSAA target -> black.
    t = replace_once(t, T3 + 'setclearcolor\t\t0 1 0 0\n', T3 + 'setclearcolor\t\t0 0 0 0\n')
    # 3. Foreground: split the stock RenderScene_Foreground around its background blit.
    ps, pe = block(t, 'proc RenderScene_Foreground\n', 'endproc\n')
    proc = t[ps:pe]
    blit_s = one(proc, '\tsettexture')
    blit_e = proc.index('\trenderquad\n', blit_s) + len('\trenderquad\n')
    head = proc[len('proc RenderScene_Foreground\n'):blit_s]
    blit = proc[blit_s:blit_e]
    rest = proc[blit_e:-len('endproc\n')]
    if 'BackgroundShader' not in blit or 'backgroundTexture' not in blit:
        fail('background blit not found in RenderScene_Foreground')
    new_procs = ('\n// Venom true stereo: RenderScene_Foreground split around its background blit\n'
                 'proc RenderScene_ForegroundOpaque\n' + head + 'endproc\n\n'
                 'proc RenderScene_ForegroundRest\n' + rest + 'endproc\n')
    t = t[:pe] + new_procs + t[pe:]
    call_fg = T3 + 'callproc\t\t\tRenderScene_Foreground\n'
    blit3 = ''.join(T3 + ln.strip() + '\n' for ln in blit.splitlines() if ln.strip() and not ln.strip().startswith('//'))
    t = replace_once(t, call_fg,
                     T3 + '// Venom true stereo: opaque foreground per eye, one full-width background\n' +
                     T3 + '// blit (each half samples its own eye), then the rest per eye\n' +
                     per_eye(T3, ['0 0 640 720', '640 0 640 720'],
                             T3 + 'callproc\t\t\tRenderScene_ForegroundOpaque\n', 'Msaa4xFrameBuffer'.join(['0 0 ', ''])) +
                     blit3 +
                     per_eye(T3, ['0 0 640 720', '640 0 640 720'],
                             T3 + 'callproc\t\t\tRenderScene_ForegroundRest\n', '0 0 Msaa4xFrameBuffer'))
    # 4. No-fake-DOF path: the whole scene per eye.
    t = replace_once(t, T3 + 'callproc\t\t\tRenderScene\t\t\n',
                     T3 + '// Venom true stereo: the scene once per eye\n' +
                     per_eye(T3, ['0 0 640 720', '640 0 640 720'], T3 + 'callproc\t\t\tRenderScene\n',
                             '0 0 Msaa4xFrameBuffer'))
    # 5. HUD per eye.
    ui = '\trenderbin\t\trenderui\n'
    t = replace_once(t, ui,
                     '\t// Venom true stereo: HUD once per eye at screen depth (716, not 720: the GPU eye\n'
                     '\t// test, |YSCALE| 360, leaves it unshifted)\n' +
                     per_eye('\t', ['0 2 640 716', '640 2 640 716'], ui, '0 0 FrameBuffer'))
    # 6. Motion blur: masks + boxer velocity per half of the velocity target.
    zs = one(t, '\t// Z-Pass to mask the boxers in the velocity buffer\n')
    ve = t.index('\trenderbin \t\tVelocityBoxers\n', zs) + len('\trenderbin \t\tVelocityBoxers\n')
    seg = t[zs:ve]
    cmds = ''.join(ln + '\n' for ln in seg.splitlines() if ln.strip() and not ln.strip().startswith('//'))
    t = t[:zs] + ('\t// Venom true stereo: masks and velocity once per eye half (256x512 each)\n' +
                  per_eye('\t', ['0 0 256 512', '256 0 256 512'], cmds, '0 0 Velocity_RT')) + t[ve:]
    nv = one(t, '\tsetshader\t\tVelocity_ShaderVelocity noVelocityProject\n')
    nl = '\tsetshader\t\tVelocity_ShaderVelocity noVelocityProject\n\trenderbin \t\tVelocityBoxers\n'
    if not t.startswith(nl, nv):
        fail('noVelocityProject pass changed')
    t = t[:nv] + ('\tsetshader\t\tVelocity_ShaderVelocity noVelocityProject\n'
                  '\t// Venom true stereo: mask once per eye half\n' +
                  per_eye('\t', ['0 0 256 512', '256 0 256 512'], '\trenderbin \t\tVelocityBoxers\n',
                          '0 0 Velocity_RT')) + t[nv + len(nl):]
    # 7. SSAO geometry passes per half of the 640x360 SSAO buffer.
    gs = one(t, 'proc GenerateSSAO\n')
    a_s = t.index('\tsetrenderstate\tStencilRef 0', gs)
    a_e = t.index('\trenderbin\t\tSSAO_objects\n', a_s) + len('\trenderbin\t\tSSAO_objects\n')
    bake = t[a_s:a_e]
    g_s = t.index('\tifnot static gUseChampionModeShaders\n', a_e)
    g_e = t.index('\tendif', g_s)
    g_e = t.index('\n', g_e) + 1
    ground = t[g_s:g_e]
    if 'SSAO_groundplanes' not in ground or 'render_ao_ground' not in ground:
        fail('SSAO ground-plane pass changed')
    ssao = lambda p: ('\t// Venom true stereo: per-eye SSAO (left/right halves of the 640x360 buffer)\n' +
                      per_eye('\t', ['0 0 320 360', '320 0 320 360'], '\tcallproc\t\t' + p + '\n', '0 0 SSAO_Color'))
    t = t[:g_s] + ssao('SSAO_GroundAO') + t[g_e:]
    t = t[:a_s] + ssao('SSAO_BakeGeometry') + t[a_e:]
    procs = ('\n// Venom true stereo: SSAO geometry passes, drawn once per eye\nproc SSAO_BakeGeometry\n' +
             bake + 'endproc\n\nproc SSAO_GroundAO\n' + ground + 'endproc\n\n')
    gs = one(t, 'proc GenerateSSAO\n')
    return t[:gs] + procs + t[gs:]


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
