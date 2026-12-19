import { useLayoutEffect, useRef, type RefObject } from "react";

// Transient feedback only. The native linear RAW renderer always supplies
// the settled preview and export, including highlight recovery and local tone.
const vertex = `#version 300 es
out vec2 uv;
void main() {
  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  uv = vec2(p.x, 1.0 - p.y);
  gl_Position = vec4(2.0 * p - 1.0, 0.0, 1.0);
}`;
const fragment = `#version 300 es
precision highp float;
in vec2 uv;
uniform sampler2D photo;
uniform float d[34];
out vec4 result;
const vec3 weights = vec3(.2126, .7152, .0722);
void main() {
  vec3 c = texture(photo, uv).rgb;
  vec2 px = 1.0 / vec2(textureSize(photo, 0));
  vec3 blur = .25 * (texture(photo, uv + vec2(px.x,0)).rgb +
                    texture(photo, uv - vec2(px.x,0)).rgb +
                    texture(photo, uv + vec2(0,px.y)).rgb +
                    texture(photo, uv - vec2(0,px.y)).rgb);
  vec3 detail = c - blur;
  c += detail * (.018*d[24] + .012*d[33] - .009*d[7]);
  c = pow(max(c, vec3(0)), vec3(2.2));
  c *= exp2(vec3(d[1]*.008, d[2]*.006, -d[1]*.008) + d[0]);
  float l = dot(c, weights);
  float h = l / (l + .35), s = 1. / (1. + 8.*l);
  float hdr = .01*d[23] + .04*d[32];
  c *= exp2(.018*(d[3]*h*h + d[4]*s) + .012*d[5]*h + hdr*(s-h));
  c += .00055*d[6]*s*s;
  c = (c - .12) * (1. + .003*d[25]) + .12;
  float chroma = max(c.r,max(c.g,c.b)) - min(c.r,min(c.g,c.b));
  c = mix(vec3(dot(c,weights)), c, 1. + .01*(d[26] + d[27]*(1.-clamp(chroma,0.,1.))));
  result = vec4(pow(clamp(c,0.,1.),vec3(1./2.2)),1.);
}`;

function renderer(canvas: HTMLCanvasElement) {
  const gl = canvas.getContext("webgl2", {
    alpha: false,
    antialias: false,
    depth: false,
    failIfMajorPerformanceCaveat: true,
  });
  if (!gl) return;
  const program = gl.createProgram();
  if (!program) return;
  for (const [type, code] of [
    [gl.VERTEX_SHADER, vertex],
    [gl.FRAGMENT_SHADER, fragment],
  ] as const) {
    const shader = gl.createShader(type);
    if (!shader) {
      gl.deleteProgram(program);
      return;
    }
    gl.shaderSource(shader, code);
    gl.compileShader(shader);
    gl.attachShader(program, shader);
    gl.deleteShader(shader);
  }
  gl.linkProgram(program);
  if (!gl.getProgramParameter(program, gl.LINK_STATUS)) {
    gl.deleteProgram(program);
    return;
  }
  gl.useProgram(program);
  const uniform = gl.getUniformLocation(program, "d[0]");
  const texture = gl.createTexture();
  gl.bindTexture(gl.TEXTURE_2D, texture);
  gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
  for (const axis of [gl.TEXTURE_WRAP_S, gl.TEXTURE_WRAP_T])
    gl.texParameteri(gl.TEXTURE_2D, axis, gl.CLAMP_TO_EDGE);

  let uploaded = "";
  return {
    draw(img: HTMLImageElement, url: string, delta: number[]) {
      if (
        !img.complete ||
        !img.naturalWidth ||
        img.currentSrc !== url ||
        gl.isContextLost()
      )
        return false;
      if (uploaded !== url) {
        const scale = Math.min(
          1,
          2048 / Math.max(img.naturalWidth, img.naturalHeight),
        );
        canvas.width = Math.max(1, Math.round(img.naturalWidth * scale));
        canvas.height = Math.max(1, Math.round(img.naturalHeight * scale));
        gl.viewport(0, 0, canvas.width, canvas.height);
        let input: TexImageSource = img;
        if (scale < 1) {
          const proxy = document.createElement("canvas");
          proxy.width = canvas.width;
          proxy.height = canvas.height;
          const ctx = proxy.getContext("2d");
          if (!ctx) return false;
          ctx.drawImage(img, 0, 0, proxy.width, proxy.height);
          input = proxy;
        }
        gl.texImage2D(
          gl.TEXTURE_2D,
          0,
          gl.RGBA,
          gl.RGBA,
          gl.UNSIGNED_BYTE,
          input,
        );
        if (gl.getError()) return false;
        uploaded = url;
      }
      gl.uniform1fv(uniform, delta);
      gl.drawArrays(gl.TRIANGLES, 0, 3);
      return !gl.getError();
    },
    dispose() {
      gl.deleteTexture(texture);
      gl.deleteProgram(program);
    },
  };
}

export function LiveColor({
  source,
  url,
  delta,
  ready,
}: {
  ready: RefObject<boolean>;
  source: RefObject<HTMLImageElement | null>;
  url: string;
  delta?: number[];
}) {
  const canvas = useRef<HTMLCanvasElement>(null);
  const gpu = useRef<ReturnType<typeof renderer>>(undefined);
  useLayoutEffect(() => {
    const el = canvas.current!;
    const lost = () => {
      ready.current = false;
      el.hidden = true;
      gpu.current = undefined;
    };
    el.addEventListener("webglcontextlost", lost);
    return () => {
      ready.current = false;
      el.removeEventListener("webglcontextlost", lost);
      gpu.current?.dispose();
      gpu.current = undefined;
    };
  }, [ready]);
  useLayoutEffect(() => {
    const el = canvas.current!;
    if (!delta || delta.length !== 34) {
      el.hidden = true;
      return;
    }
    const id = requestAnimationFrame(() => {
      try {
        gpu.current ??= renderer(el);
        el.hidden =
          !source.current || !gpu.current?.draw(source.current, url, delta);
        ready.current = !el.hidden;
      } catch {
        ready.current = false;
        el.hidden = true;
      }
    });
    return () => cancelAnimationFrame(id);
  }, [delta, source, url, ready]);
  return <canvas ref={canvas} hidden aria-hidden="true" />;
}
