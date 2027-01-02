// Makes mermaid.js from beautiful-mermaid, for Qt's JavaScript engine. Only needed to update it:
//   npm ci --ignore-scripts && npm rebuild esbuild && node build.mjs
import { build } from 'esbuild'
import fs from 'node:fs'

const letters = '\\u00aa-\\u02ff\\u0370-\\u1fff\\u3040-\\ud7ff\\uf900-\\ufdff' // Qt knows no \p{L}
const qt = {
    name: 'qt',
    setup(b) {
        b.onLoad({ filter: /beautiful-mermaid\/dist\/index\.js$/ }, a => {
            let s = fs.readFileSync(a.path, 'utf8')
            const put = (from, to) => {
                if (!s.includes(from)) throw Error('not there any more: ' + from)
                s = s.split(from).join(to)
            }
            put('/\\p{Emoji_Presentation}|\\p{Extended_Pictographic}/u', '/[\\u2600-\\u27bf\\u2b00-\\u2bff]|[\\ud83c-\\ud83e][\\udc00-\\udfff]/')
            put('\\p{L}', letters)
            put('/(?<!\\*)\\*([^\\s*](?:[^*]*[^\\s*])?)\\*(?!\\*)/g, "<i>$1</i>"', '/(^|[^*])\\*([^\\s*](?:[^*]*[^\\s*])?)\\*(?!\\*)/g, "$1<i>$2</i>"')
            return { contents: s, loader: 'js' }
        })
    },
}
await build({
    stdin: { contents: "import { renderMermaidSVG } from 'beautiful-mermaid'; window.mermaid = s => renderMermaidSVG(s, { bg: '#ffffff', fg: '#000000' })", resolveDir: '.' },
    bundle: true, minify: true, format: 'iife', target: 'es2016', outfile: 'mermaid.js', alias: { entities: './entities.js' }, plugins: [qt],
})
