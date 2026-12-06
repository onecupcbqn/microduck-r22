"""Exercise the shipping producer with synthetic readbacks and a mid-leg pause."""
import importlib.machinery
import importlib.util
import unittest
loader=importlib.machinery.SourceFileLoader('r22ctl','./r22-bodyctl')
spec=importlib.util.spec_from_loader(loader.name,loader)
ctl=importlib.util.module_from_spec(spec)
loader.exec_module(ctl)

class MotionTests(unittest.TestCase):
    def test_resume_rebuilds_from_new_physical_position(self):
        epoch=[5]
        pos={14:160,15:158}
        moves=[]
        release=[]
        states=[(True,5),(False,6),(True,7),(True,7)]
        def status():
            running,e=states.pop(0)
            epoch[0]=e
            return dict(boot=8,epoch=e,pending=0,fresh=1,running=running)
        def exchange(s):
            words=s.split()
            if words[0]=='IDENTIFY':return []
            if words[0]=='RELEASE':
                self.assertEqual(int(words[1]),8)
                release.append(int(words[2]));return []
            e,sid=map(int,words[1:3])
            if words[0]=='POSITION':
                if len(moves)==1 and e==5:
                    pos[14]=225            # operator moved the unloaded horn
                    raise ctl.Gated()
                return [str(pos[sid])]
            self.assertEqual(epoch[0],e)
            pos[sid]=int(words[3]);moves.append((e,sid,pos[sid]));return []
        ctl.swing(status,exchange,lambda _:None,max_legs=2)
        self.assertEqual(moves,[(5,14,230),(7,14,150),(7,15,238)])
        self.assertEqual(release,[14,15])
    def test_reboot_never_replays(self):
        states=iter([(3,1),(4,1)])
        def status():
            boot,e=next(states)
            return dict(boot=boot,epoch=e,pending=0,fresh=1,running=1)
        def exchange(s):
            if s.startswith('IDENTIFY'):return []
            if s.startswith('POSITION'):
                raise ctl.Gated()
            self.assertTrue(s.startswith('RELEASE '))
        with self.assertRaisesRegex(RuntimeError,'restarted'):
            ctl.swing(status,exchange,lambda _:None)
    def test_voltage_limit(self):
        with self.assertRaises(ValueError):
            ctl.set_voltage(9400)
if __name__=='__main__':
    unittest.main()
