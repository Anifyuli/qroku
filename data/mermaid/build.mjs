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
            // A-->B: the arrow is no part of the name. Names may have any letters, arrows any length, and ends with o and x.
            const word = '[\\w' + letters + ']'
            put('[\\w-]+', word + '+(?:-' + word + '+)*')
            put('[\\w][\\w-]*', word + '+(?:-' + word + '+)*')
            put('/^(<)?(-->|-.->|==>|---|-\\.-|===)', '/^([<ox])?(--+(?:[->]|[ox](?=\\s))|-\\.+-(?:>|[ox](?=\\s))?|==+(?:[=>]|[ox](?=\\s)))')
            put('/^(<)?(--|-\\.|==)\\s+(.+?)\\s+(-->|---|\\.\\->|-\\.\\-|==>|===)/', '/^([<ox])?(--|-\\.|==)\\s*([^\\s>=.-].*?)\\s*(--+(?:[->]|[ox](?=\\s))|\\.+->?|==+(?:[=>]|[ox](?=\\s)))/')
            put('if (op === "-.->") return "dotted"', 'if (op[1] === ".") return "dotted"')
            put('if (op === "==>") return "thick"', 'if (op[0] === "=") return "thick"')
            put('if (!textMatch) break', 'if (!textMatch) throw Error("cannot read: " + remaining)') // no diagram is better than a wrong one
            return { contents: s, loader: 'js' }
        })
    },
}
await build({
    stdin: { resolveDir: '.', contents: String.raw`
        import { renderMermaidSVG } from 'beautiful-mermaid'
        window.mermaid = s => {
            if (/^\s*(graph|flowchart)\b/m.test(s)) s = s.replace(/("[^"\n]*"|[#&]#?\w+;)|;/g, (all, keep) => keep || '\n')
            const svg = renderMermaidSVG(s, { bg: '#ffffff', fg: '#000000' })
            if (!svg.includes('<text')) throw Error('nothing in it')
            return svg
        }` },
    bundle: true, minify: true, format: 'iife', target: 'es2016', outfile: 'mermaid.js', alias: { entities: './entities.js' }, plugins: [qt],
})
