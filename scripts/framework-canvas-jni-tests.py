"""Reject corrupt JNI tables against actual third-party managed declarations."""
import argparse,importlib.util,shutil,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('canvas_audit',ROOT/'scripts/framework-canvas-jni-audit.py');audit=importlib.util.module_from_spec(spec);spec.loader.exec_module(audit)
def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['framework','jni']:p.add_argument('--'+name,required=True)
    p.add_argument('--fonts',action='store_true')
    p.add_argument('--images',action='store_true')
    p.add_argument('--javap',default='/usr/lib/jvm/java-21-openjdk-amd64/bin/javap');a=p.parse_args()
    framework=Path(a.framework).resolve();jni=Path(a.jni).resolve();javap=Path(a.javap).resolve()
    result=audit.audit(framework,jni,javap,a.images,a.fonts);audit.require(result['passed'] and result['native_methods']==((279 if a.images else 259)+(48 if a.fonts else 0)),'Missing positive native coverage')
    controls=[
        ('critical annotation changed','MAKE_JNI_CRITICAL_NATIVE_METHOD("nIsOpaque"','MAKE_JNI_NATIVE_METHOD("nIsOpaque"'),
        ('return descriptor changed','"nGetWidth", "(J)I"','"nGetWidth", "(J)J"'),
        ('duplicate native method','"nGetWidth", "(J)I"','"nGetHeight", "(J)I"'),
        ('unchecked pointer admitted','MAKE_JNI_CRITICAL_NATIVE_METHOD("nGetWidth", "(J)I", CanvasJNI::getWidth)','{"nGetWidth", "(J)I", (void*)CanvasJNI::getWidth}'),
    ]
    for label,old,new in controls:
        with tempfile.TemporaryDirectory(prefix='androdos-canvas-audit-') as temporary:
            directory=Path(temporary)
            for name in {row[1] for row in audit.TABLES+(audit.IMAGE_TABLES if a.images else [])+(audit.FONT_TABLES if a.fonts else [])}:
                (directory/name).parent.mkdir(parents=True,exist_ok=True)
                shutil.copyfile(jni/name,directory/name)
            file=directory/'android_graphics_Canvas.cpp';text=file.read_text();audit.require(text.count(old)==1,'Control no longer targets a unique native method');file.write_text(text.replace(old,new,1))
            try:audit.audit(framework,directory,javap,a.images,a.fonts)
            except ValueError as error:print(label+': rejected: '+str(error),flush=True)
            else:raise AssertionError('Admitted corrupt JNI table: '+label)
    print('Four corrupt native-table controls rejected; '+str(result['native_methods'])+' original descriptors/annotations passed. No Java execution asserted.')
if __name__=='__main__':main()
