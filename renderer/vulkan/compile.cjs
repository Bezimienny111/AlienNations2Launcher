const fs = require("node:fs");
const glslang = require(process.argv[2] + "/dist/node-devel/glslang.js")();
function compile(stage, extension) {
    const source = fs.readFileSync(__dirname + "/quad." + extension, "utf8");
    const words = glslang.compileGLSL(source, stage);
    return "constexpr uint32_t " + stage + "Code[] = {" + words.join(",") + "};\n";
}
fs.writeFileSync(process.argv[3], compile("vertex", "vert") + compile("fragment", "frag"));
