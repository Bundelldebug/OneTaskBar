fn main() {
    println!("cargo:rerun-if-changed=assets/lunetra.ico");
    println!("cargo:rerun-if-changed=assets/lunetra.rc");
    embed_resource::compile("assets/lunetra.rc", embed_resource::NONE)
        .manifest_required()
        .unwrap();
}
